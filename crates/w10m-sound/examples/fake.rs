//! For tests: stands in for the kernel. fake SOCKET MODE [RAW], one connection with an "a" line and a memory:
//! play: RAW (16 bits, stereo) over and over, 10 s, stops for 5 s, 10 s more; then the connection ends in the middle.
//! kill: this process kills itself after 5 s of sound. long: plays 60 s.
//! garbage: every number of the memory is changed at random, as fast as it goes, for 20 s.
//! open, short, small, magic: a memory that is not sealed, sealed but too short, cut after it was sent, of another kind.
#[cfg(target_os = "android")]
mod it {
    use std::ffi::{c_int, c_long, c_void};
    use std::os::android::net::SocketAddrExt;
    use std::os::fd::AsRawFd;
    use std::os::unix::net::{SocketAddr, UnixListener, UnixStream};
    use std::sync::atomic::{AtomicU32, AtomicU64, Ordering::SeqCst};
    use std::time::{Duration, Instant};
    use w10msound::ring::{FRAMES, SIZE};

    extern "C" {
        fn syscall(n: c_long, ...) -> c_long;
        fn mmap(at: *mut c_void, n: usize, prot: c_int, flags: c_int, fd: c_int, from: i64) -> *mut c_void;
        fn ftruncate(fd: c_int, n: i64) -> c_int;
        fn fcntl(fd: c_int, what: c_int, ...) -> c_int;
        fn sendmsg(fd: c_int, m: *const [usize; 7], flags: c_int) -> isize;
        fn getpid() -> c_int;
        fn kill(pid: c_int, s: c_int) -> c_int;
    }
    struct Memory(*mut u8);
    impl Memory {
        fn u32(&self, at: usize) -> &AtomicU32 {
            unsafe { &*(self.0.add(at) as *const AtomicU32) }
        }
        fn u64(&self, at: usize) -> &AtomicU64 {
            unsafe { &*(self.0.add(at) as *const AtomicU64) }
        }
        fn runs(&self, pid: u32) {
            self.u32(80).store(pid, SeqCst);
            self.u32(84).fetch_add(1, SeqCst);
            unsafe { syscall(98, self.0.add(84), 1, i32::MAX, 0usize, 0usize, 0) };
        }
    }
    fn send(s: &UnixStream, line: &str, fd: c_int) {
        let mut control = [20u64, 1 | 1 << 32, fd as u64]; // SOL_SOCKET, SCM_RIGHTS
        let iov = [line.as_ptr() as usize, line.len()];
        let m = [0, 0, iov.as_ptr() as usize, 1, control.as_mut_ptr() as usize, 24, 0];
        assert_eq!(unsafe { sendmsg(s.as_raw_fd(), &m, 0) }, line.len() as isize);
    }

    pub fn main() {
        let a: Vec<String> = std::env::args().collect();
        let mode = a[2].as_str();
        let fd = unsafe { syscall(279, c"fake-sound".as_ptr(), 2) } as c_int;
        let size = if mode == "short" { SIZE as i64 - 4096 } else { SIZE as i64 };
        unsafe { ftruncate(fd, size) };
        let m = Memory(unsafe { mmap(std::ptr::null_mut(), SIZE, 3, 1, fd, 0) } as *mut u8);
        for (i, v) in [0x4B505350, 1, 48000, if mode == "magic" { 4096 } else { FRAMES as u32 }].into_iter().enumerate() {
            m.u32(i * 4).store(v, SeqCst);
        }
        if mode != "open" && mode != "small" {
            unsafe { fcntl(fd, 1033, 2 | 4 | 1) };
        }
        let l = UnixListener::bind_addr(&SocketAddr::from_abstract_name(&a[1]).unwrap()).unwrap();
        let (s, _) = l.accept().unwrap();
        send(&s, "a 0\n", fd);
        if mode == "small" {
            unsafe { ftruncate(fd, 4096) };
        }
        let one = |n: u32| std::io::Write::write_all(&mut &s, format!("a {n}\n").as_bytes()).unwrap();
        std::thread::sleep(Duration::from_millis(300));
        let sound: Vec<u32> = a.get(3).map(|f| std::fs::read(f).unwrap().chunks_exact(4).map(|c| u32::from_le_bytes(c.try_into().unwrap())).collect()).unwrap_or_default();
        let ring = |at: u64| unsafe { &*(m.0.add(4096 + (at as usize % FRAMES) * 4) as *const AtomicU32) };
        let play = |seconds: u64| {
            let first = m.u64(64).load(SeqCst);
            let missing = m.u32(152).load(SeqCst);
            m.u64(72).store(first, SeqCst);
            one(1);
            m.runs(4711);
            let began = Instant::now();
            for i in 0..seconds * 100 {
                for k in 0..480 {
                    ring(first + i * 480 + k).store(sound[((i * 480 + k) % sound.len() as u64) as usize], SeqCst);
                }
                m.u64(64).store(first + (i + 1) * 480, SeqCst);
                let next = Duration::from_millis(i * 10).saturating_sub(Duration::from_millis(20)); // two periods ahead, as Windows
                std::thread::sleep(next.saturating_sub(began.elapsed()));
            }
            println!("sent {} frames, read {} of them, missing {}", seconds * 48000, m.u64(128).load(SeqCst) - first, m.u32(152).load(SeqCst) - missing);
        };
        match mode {
            "play" => {
                play(10);
                m.runs(0);
                one(0);
                std::thread::sleep(Duration::from_secs(5));
                play(10);
            }
            "long" => play(60),
            "kill" => {
                play(5);
                unsafe { kill(getpid(), 9) };
            }
            "garbage" => {
                one(1);
                m.runs(1);
                let (began, mut x, mut n) = (Instant::now(), 88172645463325252u64, 0u64);
                while began.elapsed() < Duration::from_secs(20) {
                    for at in (64..168).step_by(8).chain((4096..SIZE).step_by(4096)) {
                        x ^= x << 13;
                        x ^= x >> 7;
                        x ^= x << 17;
                        // Numbers near each other now and then, so that not all are refused.
                        m.u64(at).store(if x & 6 == 0 { x >> 40 } else { x }, SeqCst);
                    }
                    n += 1;
                    if n % 1000 == 0 {
                        m.runs((x & 1) as u32);
                    }
                }
                println!("{n} times garbage");
            }
            _ => std::thread::sleep(Duration::from_secs(1)),
        }
    }
}
#[cfg(target_os = "android")]
fn main() {
    it::main()
}
#[cfg(not(target_os = "android"))]
fn main() {}
