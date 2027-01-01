//! The memory with the pictures: kernel/driver/common/camera.hpp has the same in C++, and says how it is used.

use std::sync::atomic::{fence, AtomicU32, AtomicU64, Ordering::*};

const MAGIC: u32 = 0x4D41_4350;
const VERSION: u32 = 1;
const PLACES: usize = 4;
const PLACE: usize = 4 << 20;
const PICTURES_AT: usize = 4096;
pub const SIZE: usize = PICTURES_AT + PLACES * PLACE;
/// Where the pictures are, and how many bytes.
pub const PICTURES: (usize, usize) = (PICTURES_AT, PLACES * PLACE);

#[repr(C)]
struct Picture {
    number: AtomicU64,
    taken: AtomicU64,
    stream: AtomicU32,
    width: AtomicU32,
    height: AtomicU32,
    bytes: AtomicU32,
}
#[repr(C, align(64))]
struct Count {
    written: AtomicU64,
    turn: AtomicU32,
}
#[repr(C, align(64))]
struct Pictures([Picture; PLACES]);
#[repr(C)]
struct Shared {
    magic: u32,
    version: u32,
    places: u32,
    place: u32,
    count: Count,
    pictures: Pictures,
}
const _: () = {
    assert!(size_of::<Picture>() == 32);
    assert!(std::mem::offset_of!(Shared, count) == 64);
    assert!(std::mem::offset_of!(Shared, pictures) == 128);
    assert!(size_of::<Shared>() <= PICTURES_AT);
};

/// Only one at a time writes.
pub struct Places {
    shared: *const Shared,
    memory: *mut u8,
}

impl Places {
    /// # Safety
    /// `memory` is the beginning of SIZE bytes that stay, and are shared with others.
    pub unsafe fn new(memory: *mut u8) -> Option<Places> {
        let shared = memory as *const Shared;
        let s = &*shared;
        (s.magic == MAGIC && s.version == VERSION && s.places as usize == PLACES && s.place as usize == PLACE).then_some(Places { shared, memory })
    }

    fn shared(&self) -> &Shared {
        unsafe { &*self.shared }
    }

    /// Who waits for a picture waits on this; after put() they are to be woken.
    pub fn turn(&self) -> &AtomicU32 {
        &self.shared().count.turn
    }

    /// The next picture in NV12, which `fill` writes. `taken` in 100 ns.
    pub fn put(&self, stream: u32, taken: u64, width: u32, height: u32, fill: impl FnOnce(&mut [u8])) -> bool {
        let bytes = width as usize * height as usize * 3 / 2;
        if bytes == 0 || bytes > PLACE {
            return false;
        }
        let s = self.shared();
        let number = s.count.written.load(Relaxed) + 1;
        let place = number as usize % PLACES;
        let p = &s.pictures.0[place];
        p.number.store(0, Relaxed);
        fence(Release);
        p.taken.store(taken, Relaxed);
        p.stream.store(stream, Relaxed);
        p.width.store(width, Relaxed);
        p.height.store(height, Relaxed);
        p.bytes.store(bytes as u32, Relaxed);
        // The readers find out themselves when a picture was written over while they read it.
        fill(unsafe { std::slice::from_raw_parts_mut(self.memory.add(PICTURES_AT + place * PLACE), bytes) });
        p.number.store(number, Release);
        s.count.written.store(number, Release);
        s.count.turn.fetch_add(1, SeqCst);
        true
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn pictures_go_round() {
        let mut memory = vec![0u64; SIZE / 8 + 8];
        let at = memory.as_mut_ptr() as *mut u8;
        let at = unsafe { at.add(at.align_offset(64)) };
        assert!(unsafe { Places::new(at) }.is_none());
        unsafe { (at as *mut [u32; 4]).write([MAGIC, VERSION, PLACES as u32, PLACE as u32]) };
        let p = unsafe { Places::new(at) }.unwrap();
        assert!(!p.put(1, 0, 4000, 3000, |_| panic!("too large")));
        for n in 1..=9u64 {
            assert!(p.put(7, n * 10, 64, 48, |to| {
                assert_eq!(to.len(), 64 * 48 * 3 / 2);
                to.fill(n as u8)
            }));
            assert_eq!(p.turn().load(Relaxed), n as u32);
        }
        for n in 6..=9usize {
            let s = &p.shared().pictures.0[n % PLACES];
            assert_eq!((s.number.load(Relaxed), s.taken.load(Relaxed), s.stream.load(Relaxed), s.width.load(Relaxed)), (n as u64, n as u64 * 10, 7, 64));
            assert_eq!(unsafe { at.add(PICTURES_AT + n % PLACES * PLACE + 100).read() }, n as u8);
        }
    }
}
