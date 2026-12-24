//! How the server's loop waits for datagrams (#342).
//!
//! On Windows it waits with `WSAPoll` and then reads, instead of a read with `SO_RCVTIMEO`: Winsock leaves a socket
//! whose receive timed out in an undefined state, and a datagram that arrives as the timeout ends can be lost. Measured
//! on one PC with an idle server: 0.07 to 1 % of INFO requests went unanswered with the timeout, none with the wait.
//!
//! Elsewhere the read timeout stays, as before.

use std::io;
use std::net::{SocketAddr, UdpSocket};
use std::time::Duration;

/// Reads the server's socket. Keep one for the socket's life: elsewhere than on Windows it remembers the timeout
/// and blocking mode it set.
#[derive(Default)]
pub struct Receiver {
    #[cfg(not(windows))]
    timeout: Option<Duration>,
    #[cfg(not(windows))]
    nonblocking: bool,
}

impl Receiver {
    /// One datagram, waiting at most `wait` for it; with a zero wait only one that is already there. An error is
    /// `TimedOut` or `WouldBlock` when there was none, or what the socket said (on Windows `ConnectionReset` for
    /// the ICMP "port unreachable" of an earlier send).
    pub fn recv(&mut self, sock: &UdpSocket, buf: &mut [u8], wait: Duration) -> io::Result<(usize, SocketAddr)> {
        #[cfg(windows)]
        {
            if !win::readable(sock, wait)? {
                return Err(io::ErrorKind::TimedOut.into());
            }
            sock.recv_from(buf)
        }
        #[cfg(not(windows))]
        {
            let nonblocking = wait.is_zero();
            if nonblocking != self.nonblocking && sock.set_nonblocking(nonblocking).is_ok() {
                self.nonblocking = nonblocking;
            }
            if !nonblocking && self.timeout != Some(wait) && sock.set_read_timeout(Some(wait)).is_ok() {
                self.timeout = Some(wait);
            }
            sock.recv_from(buf)
        }
    }
}

#[cfg(windows)]
mod win {
    use std::io;
    use std::net::UdpSocket;
    use std::os::windows::io::AsRawSocket;
    use std::time::Duration;

    #[repr(C)]
    struct WsaPollFd {
        fd: usize,
        events: i16,
        revents: i16,
    }
    const POLLRDNORM: i16 = 0x0100;

    #[link(name = "ws2_32")]
    extern "system" {
        fn WSAPoll(fds: *mut WsaPollFd, n: u32, timeout_ms: i32) -> i32;
        fn WSAGetLastError() -> i32;
    }

    fn last_error() -> io::Error {
        io::Error::from_raw_os_error(unsafe { WSAGetLastError() })
    }

    /// Whether a datagram (or an error) waits, within `wait`, rounded up to a whole millisecond.
    pub fn readable(sock: &UdpSocket, wait: Duration) -> io::Result<bool> {
        let ms = wait.as_micros().div_ceil(1000).min(i32::MAX as u128) as i32;
        let mut fd = WsaPollFd { fd: sock.as_raw_socket() as usize, events: POLLRDNORM, revents: 0 };
        match unsafe { WSAPoll(&mut fd, 1, ms) } {
            n if n < 0 => Err(last_error()),
            0 => Ok(false),
            _ => Ok(fd.revents != 0),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::Instant;

    fn pair() -> (UdpSocket, UdpSocket) {
        let a = UdpSocket::bind("127.0.0.1:0").unwrap();
        let b = UdpSocket::bind("127.0.0.1:0").unwrap();
        (a, b)
    }

    #[test]
    fn waits_at_most_the_time_given_and_reads_what_came() {
        let (srv, cl) = pair();
        let mut rx = Receiver::default();
        let mut buf = [0u8; 64];
        let t = Instant::now();
        let e = rx.recv(&srv, &mut buf, Duration::from_millis(5)).unwrap_err();
        assert!(matches!(e.kind(), io::ErrorKind::TimedOut | io::ErrorKind::WouldBlock), "{e:?}");
        assert!(t.elapsed() < Duration::from_millis(500));
        assert!(rx.recv(&srv, &mut buf, Duration::ZERO).is_err());
        for i in 0..3u8 {
            cl.send_to(&[i], srv.local_addr().unwrap()).unwrap();
        }
        let (n, from) = rx.recv(&srv, &mut buf, Duration::from_millis(500)).unwrap();
        assert_eq!((n, buf[0], from), (1, 0, cl.local_addr().unwrap()));
        // The others, with no wait; then none.
        assert_eq!(rx.recv(&srv, &mut buf, Duration::ZERO).map(|r| (r.0, buf[0])).unwrap(), (1, 1));
        assert_eq!(rx.recv(&srv, &mut buf, Duration::ZERO).map(|r| (r.0, buf[0])).unwrap(), (1, 2));
        assert!(rx.recv(&srv, &mut buf, Duration::ZERO).is_err());
        // The socket still sends as before (blocking) after a zero wait.
        srv.send_to(b"ok", cl.local_addr().unwrap()).unwrap();
        cl.set_read_timeout(Some(Duration::from_secs(2))).unwrap();
        assert_eq!(cl.recv_from(&mut buf).unwrap().0, 2);
    }

    #[test]
    fn none_lost_while_the_wait_keeps_ending() {
        // Many short waits that end with nothing, with datagrams arriving between and during them: the case that
        // lost some with SO_RCVTIMEO on Windows.
        let (srv, cl) = pair();
        let mut rx = Receiver::default();
        let to = srv.local_addr().unwrap();
        let sender = std::thread::spawn(move || {
            for i in 0..600u32 {
                cl.send_to(&i.to_le_bytes(), to).unwrap();
                std::thread::sleep(Duration::from_micros(1500 + (i % 7) as u64 * 700));
            }
        });
        let mut seen = vec![false; 600];
        let mut buf = [0u8; 16];
        let end = Instant::now() + Duration::from_secs(20);
        while seen.iter().any(|s| !s) && Instant::now() < end {
            if let Ok((4, _)) = rx.recv(&srv, &mut buf, Duration::from_millis(1)) {
                seen[u32::from_le_bytes(buf[..4].try_into().unwrap()) as usize] = true;
            }
        }
        sender.join().unwrap();
        let lost: Vec<usize> = (0..600).filter(|&i| !seen[i]).collect();
        assert!(lost.is_empty(), "lost {lost:?}");
    }
}
