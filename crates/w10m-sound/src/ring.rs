//! The reader's end of the memory that the kernel describes in kernel/driver/common/sound.hpp.
//!
//! Windows' side can write anything there at any moment. So every number is read once, checked, and then used from the
//! copy; places in the ring are cut to its size; and the frames themselves are only ever copied.

use std::sync::atomic::{fence, AtomicI16, AtomicU32, AtomicU64, Ordering::*};

pub const FRAMES: usize = 16384;
pub const SIZE: usize = RING_AT + FRAMES * 4;
const RING_AT: usize = 4096;
const HEAD: [u32; 4] = [0x4B505350, 1, 48000, FRAMES as u32];

#[repr(C, align(64))]
struct Writer {
    written: AtomicU64,
    from: AtomicU64,
    running: AtomicU32,
    turn: AtomicU32,
}
#[repr(C, align(64))]
struct Reader {
    read: AtomicU64,
    read_at: AtomicU64,
    reader: AtomicU32,
    latency: AtomicU32,
    missing: AtomicU32,
}
#[repr(C)]
struct Shared {
    head: [AtomicU32; 4],
    writer: Writer,
    reader: Reader,
}
const _: () = assert!(std::mem::offset_of!(Shared, writer) == 64 && std::mem::offset_of!(Shared, reader) == 128 && size_of::<Shared>() <= RING_AT);

pub struct Ring(*const u8);
unsafe impl Send for Ring {}
unsafe impl Sync for Ring {}

impl Ring {
    /// # Safety
    /// `at` points to `SIZE` bytes, aligned to 64, that can be written and stay as long as this is used.
    pub unsafe fn new(at: *const u8) -> Option<Ring> {
        let r = Ring(at);
        (0..4).all(|i| r.shared().head[i].load(Relaxed) == HEAD[i]).then_some(r)
    }

    fn shared(&self) -> &Shared {
        unsafe { &*(self.0 as *const Shared) }
    }

    fn sample(&self, i: usize) -> i16 {
        // Two samples for a frame. Atomic, because the other side writes at the same time if it does not keep to the rules.
        unsafe { (*(self.0.add(RING_AT) as *const AtomicI16).add(i % (FRAMES * 2))).load(Relaxed) }
    }

    /// Whether Windows plays.
    pub fn running(&self) -> bool {
        self.shared().writer.running.load(Acquire) != 0
    }

    /// Changes, and wakes those who wait on it with a futex, whenever Windows starts or stops to play.
    pub fn turn(&self) -> &AtomicU32 {
        &self.shared().writer.turn
    }

    /// From now on nothing but `take` takes frames out; `now` is CLOCK_BOOTTIME in ns.
    pub fn begin(&self, now: u64, latency: u32) {
        let r = &self.shared().reader;
        r.latency.store(latency, Relaxed);
        r.read_at.store(now, Relaxed);
        r.reader.store(1, Release);
    }

    /// Windows goes on by the clock, and nobody hears it.
    pub fn end(&self) {
        self.shared().reader.reader.store(0, Release);
    }

    /// The next frames, two samples for each; what is not there is silence. Gives how many there were.
    pub fn take(&self, out: &mut [i16], now: u64) -> usize {
        let s = self.shared();
        let want = out.len() / 2;
        let mut n = 0;
        if self.running() {
            let written = s.writer.written.load(Acquire);
            let mut at = s.reader.read.load(Relaxed).max(s.writer.from.load(Relaxed));
            match written.checked_sub(at) {
                Some(there) if there <= FRAMES as u64 => n = want.min(there as usize),
                _ => at = written, // cannot be: nothing is there, and it goes on from here
            }
            let first = (at % FRAMES as u64) as usize * 2;
            for (i, o) in out[..n * 2].iter_mut().enumerate() {
                *o = self.sample(first + i);
            }
            fence(Release);
            s.reader.read.store(at.wrapping_add(n as u64), Release);
            s.reader.read_at.store(now, Relaxed);
            // The other side has given it up if this one did nothing for long, as when Android had stopped the app.
            s.reader.reader.store(1, Release);
            if n < want {
                s.reader.missing.fetch_add((want - n) as u32, Relaxed);
            }
        }
        out[n * 2..].fill(0);
        n
    }

    pub fn missing(&self) -> u32 {
        self.shared().reader.missing.load(Relaxed)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[repr(align(64))]
    struct Memory(#[allow(dead_code)] [u8; SIZE]);

    fn ring() -> (Box<Memory>, Ring) {
        let m = Box::new(Memory([0; SIZE]));
        let r = Ring(m.0.as_ptr());
        for i in 0..4 {
            r.shared().head[i].store(HEAD[i], Relaxed);
        }
        let r = unsafe { Ring::new(r.0) }.unwrap();
        for i in 0..FRAMES * 2 {
            unsafe { (*(r.0.add(RING_AT) as *const AtomicI16).add(i)).store((i / 2) as i16, Relaxed) };
        }
        (m, r)
    }

    #[test]
    fn frames_come_in_order_and_around_the_end() {
        let (_m, r) = ring();
        let w = &r.shared().writer;
        w.running.store(5, Relaxed);
        r.shared().reader.read.store(FRAMES as u64 - 10, Relaxed);
        w.written.store(FRAMES as u64 + 20, Relaxed);
        let mut out = [7i16; 80];
        assert_eq!(r.take(&mut out, 1), 30);
        let expected: Vec<i16> = (0..30).flat_map(|i| [((FRAMES - 10 + i) % FRAMES) as i16; 2]).chain([0; 20]).collect();
        assert_eq!(out[..], expected[..]);
        assert_eq!((r.take(&mut out, 2), out), (0, [0; 80]));
        assert_eq!(r.missing(), 10 + 40);
        w.from.store(FRAMES as u64 + 25, Relaxed); // a new stream: what was before is not played
        w.written.store(FRAMES as u64 + 26, Relaxed);
        assert_eq!((r.take(&mut out, 3), out[0]), (1, 25));
    }

    #[test]
    fn nothing_that_stands_there_does_harm() {
        let (_m, r) = ring();
        let mut x = 1u64;
        let mut any = || {
            x = x.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
            match x >> 62 {
                0 => x >> 40,
                1 => u64::MAX - (x >> 50),
                _ => x,
            }
        };
        let mut out = [0i16; 1922];
        for _ in 0..200_000 {
            let (w, s) = (&r.shared().writer, &r.shared().reader);
            w.running.store(any() as u32, Relaxed);
            w.written.store(any(), Relaxed);
            w.from.store(any(), Relaxed);
            s.read.store(any(), Relaxed);
            let n = any() as usize % 961;
            assert!(r.take(&mut out[..n * 2], any()) <= n);
        }
    }

    #[test]
    fn other_memory_is_refused() {
        let (_m, r) = ring();
        r.shared().head[1].store(2, Relaxed);
        assert!(unsafe { Ring::new(r.0) }.is_none());
    }
}
