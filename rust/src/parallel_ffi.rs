//! Sharing C++ work between cores (`gb_parallel_for` in `include/gb_rust.h`): the C++
//! side hands over a function and a number of tasks, and [`crate::workers`] runs them
//! on every core. Used where the work itself is still C++ (finding which parts touch).

use crate::ffi::{guard, GB_RUST_BAD_INPUT, GB_RUST_INTERNAL, GB_RUST_OK};
use crate::workers;
use std::ffi::c_void;

/// One C++ task: called with `ctx` and the task's number.
pub type GbTask = Option<unsafe extern "C" fn(ctx: *mut c_void, task: usize)>;

/// Run `task(ctx, i)` for every `i` in `0..count`, spread over the cores, and wait for all
/// of them. Tasks may run in any order and at the same time, so each must only write
/// what is its own. GB_RUST_OK; GB_RUST_BAD_INPUT (no task); GB_RUST_INTERNAL (a bug).
///
/// # Safety
/// `task` must be safe to call from any thread, at the same time as itself with other task
/// numbers, with `ctx`; and must not unwind.
#[no_mangle]
pub unsafe extern "C" fn gb_parallel_for(count: usize, task: GbTask, ctx: *mut c_void) -> i32 {
    let ctx = ctx as usize; // (a plain number, so it can be shared between threads)
    guard(move || {
        let Some(task) = task else {
            return GB_RUST_BAD_INPUT;
        };
        // SAFETY: the caller promises the task is safe to run like this.
        let ok = workers::run(count, &|i| unsafe { task(ctx as *mut c_void, i) });
        if ok {
            GB_RUST_OK
        } else {
            GB_RUST_INTERNAL
        }
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicU32, Ordering};

    unsafe extern "C" fn mark(ctx: *mut c_void, i: usize) {
        // SAFETY: the test passes a slice of counters at least as long as the task count.
        unsafe { (*(ctx as *const AtomicU32).add(i)).fetch_add(1, Ordering::Relaxed) };
    }

    #[test]
    fn every_task_runs_once() {
        let marks: Vec<AtomicU32> = (0..500).map(|_| AtomicU32::new(0)).collect();
        // SAFETY: `mark` only touches its own counter.
        let r = unsafe { gb_parallel_for(marks.len(), Some(mark), marks.as_ptr() as *mut c_void) };
        assert_eq!(r, GB_RUST_OK);
        assert!(marks.iter().all(|m| m.load(Ordering::Relaxed) == 1));
        // SAFETY: no task.
        assert_eq!(
            unsafe { gb_parallel_for(3, None, std::ptr::null_mut()) },
            GB_RUST_BAD_INPUT
        );
    }
}
