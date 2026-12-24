use std::process::Command;

#[test]
fn mixed_report_requires_all_29_bots_and_their_cars() {
    let out = Command::new(env!("CARGO_BIN_EXE_vimp-netbench"))
        .args(["--synctest", "mixed", "--players", "29", "--secs", "1", "--profile", "lan", "--phase0", "--csv"])
        .output().unwrap();
    assert!(out.status.success(), "{}", String::from_utf8_lossy(&out.stderr));
    let text = String::from_utf8(out.stdout).unwrap();
    let lines: Vec<_> = text.lines().collect();
    assert_eq!(lines.len(), 2);
    let row: Vec<_> = lines[1].split(',').collect();
    assert_eq!(&row[..7], &["Mixed", "lan", "1", "29", "29", "13", "1"]);
    assert!(row[12].parse::<u64>().unwrap() > 0);
}
