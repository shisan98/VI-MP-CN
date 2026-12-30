//! The game's goodbye to its server, said by `vimp nui` once the game's process is gone. A game that is closed, killed or
//! crashes runs nothing of VI:MP on its way out, so the others saw that player stand still until the server gave up on them
//! 20 s later. vimp.dll says beforehand what to send, where, and from which port (frame TO_GOODBYE): from the port the
//! game had, which its end set free, the server takes it for the player's own.

use std::net::{Ipv4Addr, Ipv6Addr, SocketAddr, UdpSocket};
use std::time::Duration;

/// How many times it is sent: it is one datagram, with no answer.
const TIMES: u32 = 3;

#[derive(Clone, Debug, PartialEq)]
pub struct Goodbye {
    server: SocketAddr,
    port: u16,
    datagram: Vec<u8>,
}

impl Goodbye {
    /// The frame's fields: the server (`1.2.3.4:7788`, `[::1]:7788`), our port, the datagram. None: the game is in no server.
    pub fn read(fields: &[Vec<u8>]) -> Option<Goodbye> {
        let text = |i: usize| std::str::from_utf8(fields.get(i)?).ok();
        let g = Goodbye { server: text(0)?.parse().ok()?, port: text(1)?.parse().ok()?, datagram: fields.get(2)?.clone() };
        (g.port != 0 && !g.datagram.is_empty() && g.datagram.len() <= 64).then_some(g)
    }

    /// Only once the game's process has ended: until then the port is the game's.
    pub fn send(&self) -> std::io::Result<()> {
        let from: SocketAddr = match self.server {
            SocketAddr::V4(_) => (Ipv4Addr::UNSPECIFIED, self.port).into(),
            SocketAddr::V6(_) => (Ipv6Addr::UNSPECIFIED, self.port).into(),
        };
        let mut tries = 0;
        let socket = loop {
            match UdpSocket::bind(from) {
                Ok(s) => break s,
                Err(e) if tries == 20 => return Err(e),
                Err(_) => tries += 1,
            }
            std::thread::sleep(Duration::from_millis(50));
        };
        for i in 0..TIMES {
            if i > 0 {
                std::thread::sleep(Duration::from_millis(100));
            }
            socket.send_to(&self.datagram, self.server)?;
        }
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn fields(server: &str, port: &str, datagram: &[u8]) -> Vec<Vec<u8>> {
        vec![server.into(), port.into(), datagram.to_vec()]
    }

    #[test]
    fn it_goes_out_from_the_port_the_game_had() {
        let server = UdpSocket::bind("127.0.0.1:0").unwrap();
        server.set_read_timeout(Some(Duration::from_secs(5))).unwrap();
        let game = UdpSocket::bind("0.0.0.0:0").unwrap();
        let port = game.local_addr().unwrap().port();
        let to = server.local_addr().unwrap().to_string();
        let g = Goodbye::read(&fields(&to, &port.to_string(), b"VM\x03")).unwrap();
        // The game's port may be let go a moment after its process ended.
        let ends = std::thread::spawn(move || {
            std::thread::sleep(Duration::from_millis(200));
            drop(game);
        });
        g.send().unwrap();
        ends.join().unwrap();
        let mut b = [0u8; 16];
        let (n, from) = server.recv_from(&mut b).unwrap();
        assert_eq!((&b[..n], from.port()), (&b"VM\x03"[..], port));
    }

    #[test]
    fn what_is_no_goodbye_is_none() {
        assert!(Goodbye::read(&fields("[::1]:7788", "5000", b"VM\x03")).is_some());
        for (server, port, datagram) in [("", "", &b""[..]), ("host:7788", "5000", b"VM\x03"), ("1.2.3.4:7788", "0", b"VM\x03"), ("1.2.3.4:7788", "5000", b""), ("1.2.3.4:7788", "5000", &[0; 65])] {
            assert_eq!(Goodbye::read(&fields(server, port, datagram)), None);
        }
        assert_eq!(Goodbye::read(&[]), None);
    }
}
