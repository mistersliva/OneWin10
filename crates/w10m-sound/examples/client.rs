//! For tests, without the app: client SOCKET, the abstract socket that `pocketnt --session SOCKET` serves. It does with
//! the kernel's lines about sound what the app does (Link.kt, Sound.kt), through the same four functions. Each line of
//! its input is a loudness in percent, or a line for the kernel ("k 175 1", "r\tPROGRAM\targument").
#[cfg(target_os = "android")]
mod it {
    use std::ffi::{c_int, c_void};
    use std::io::{BufRead, Write};
    use std::os::android::net::SocketAddrExt;
    use std::os::fd::AsRawFd;
    use std::os::unix::net::{SocketAddr, UnixStream};
    use std::sync::atomic::{AtomicI64, Ordering::SeqCst};
    use std::time::{Duration, Instant};

    type P = *mut c_void;
    extern "C" {
        fn Java_run_w10m_app_Speaker_open(e: P, c: P, fd: c_int) -> i64;
        fn Java_run_w10m_app_Speaker_close(e: P, c: P, s: i64);
        fn Java_run_w10m_app_Speaker_loudness(e: P, c: P, s: i64, percent: c_int);
        fn Java_run_w10m_app_Speaker_state(e: P, c: P, s: i64) -> c_int;
        fn recvmsg(fd: c_int, m: *mut Msg, flags: c_int) -> isize;
    }
    #[repr(C)]
    struct Msg {
        name: P,
        name_len: u32,
        iov: *mut [usize; 2],
        iov_len: usize,
        control: *mut u64,
        control_len: usize,
        flags: c_int,
    }
    const NO: P = std::ptr::null_mut();
    static SPEAKER: AtomicI64 = AtomicI64::new(0);

    fn receive(s: &UnixStream, to: &mut [u8]) -> (isize, Option<c_int>) {
        let mut control = [0u64; 16];
        let mut iov = [to.as_mut_ptr() as usize, to.len()];
        let mut m = Msg { name: NO, name_len: 0, iov: &mut iov, iov_len: 1, control: control.as_mut_ptr(), control_len: 128, flags: 0 };
        let n = unsafe { recvmsg(s.as_raw_fd(), &mut m, 0) };
        (n, (n > 0 && m.control_len >= 20).then_some(control[2] as c_int)) // {u64 length, int level, int type, int descriptor}
    }

    pub fn main() {
        assert!(w10msound::ring::SIZE > 0); // so that the library is linked
        let began = Instant::now();
        let say = move |t: &str| println!("{:9.3} {t}", began.elapsed().as_secs_f64());
        let name = std::env::args().nth(1).expect("client SOCKET");
        std::thread::spawn(move || {
            let mut last = 0;
            loop {
                let now = unsafe { Java_run_w10m_app_Speaker_state(NO, NO, SPEAKER.load(SeqCst)) };
                if now != std::mem::replace(&mut last, now) {
                    say(&format!("state {now}"));
                }
                std::thread::sleep(Duration::from_millis(5)); // the speaker is closed only when this program ends: no race
            }
        });
        let mut s = loop {
            match UnixStream::connect_addr(&SocketAddr::from_abstract_name(&name).unwrap()) {
                Ok(s) => break s,
                Err(_) if began.elapsed() < Duration::from_secs(60) => std::thread::sleep(Duration::from_millis(50)),
                Err(e) => return say(&format!("no connection: {e}")),
            }
        };
        s.write_all(b"z 0 0\n").unwrap();
        say("connected");
        let mut to = s.try_clone().unwrap();
        std::thread::spawn(move || {
            for l in std::io::stdin().lock().lines().map_while(Result::ok) {
                if let Ok(n) = l.trim().parse() {
                    unsafe { Java_run_w10m_app_Speaker_loudness(NO, NO, SPEAKER.load(SeqCst), n) };
                } else if to.write_all(format!("{l}\n").as_bytes()).is_err() {
                    break;
                }
            }
        });
        let (mut line, mut fd, mut b) = (Vec::new(), None, [0u8; 8192]);
        loop {
            let (n, f) = receive(&s, &mut b);
            if n <= 0 {
                break;
            }
            fd = f.or(fd);
            for &c in &b[..n as usize] {
                if c != b'\n' {
                    line.push(c);
                    continue;
                }
                let t = String::from_utf8_lossy(&std::mem::take(&mut line)).into_owned();
                if t.starts_with("a ") {
                    if let Some(fd) = fd.take() {
                        let new = unsafe { Java_run_w10m_app_Speaker_open(NO, NO, fd) };
                        say(&format!("the memory for sound: {}", if new != 0 { "taken" } else { "REFUSED" }));
                        SPEAKER.store(new, SeqCst);
                    }
                    say(&t);
                } else if t.starts_with("f ") {
                    fd = None;
                } else if t.starts_with("x ") {
                    say(&t);
                }
            }
        }
        say("the connection has ended");
        let (at, old) = (Instant::now(), SPEAKER.swap(0, SeqCst));
        std::thread::sleep(Duration::from_millis(20)); // whoever asks for its state is done
        unsafe { Java_run_w10m_app_Speaker_close(NO, NO, old) };
        say(&format!("closed after {} ms", at.elapsed().as_millis() - 20));
    }
}
#[cfg(target_os = "android")]
fn main() {
    it::main()
}
#[cfg(not(target_os = "android"))]
fn main() {}
