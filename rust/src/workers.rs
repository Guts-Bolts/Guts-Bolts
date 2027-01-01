//! A few helper threads that stay around, so work can be spread over every core
//! without starting new threads each time (the physics asks many times a frame).
//!
//! [`run`] hands out task numbers `0..count` to the helpers and the calling thread,
//! and returns once every task is done. Only one job runs at a time; a second caller
//! that arrives meanwhile (a server stepping two games at once) just does its job on
//! its own thread. On the web (no threads there) everything runs on the caller.

use std::panic::{catch_unwind, AssertUnwindSafe};

/// How many threads (the caller included) a job can use here.
pub fn threads() -> usize {
    pool().map_or(1, |p| p.helpers + 1)
}

/// Run `task(i)` for every `i` in `0..count`, spread over the helper threads and this
/// one, and wait for all of them. Returns false if a task panicked (every other task
/// still ran). Tasks must not depend on each other's order.
pub fn run(count: usize, task: &(dyn Fn(usize) + Sync)) -> bool {
    if count == 0 {
        return true;
    }
    match pool() {
        Some(p) if count > 1 => p.run(count, task),
        _ => run_here(count, task),
    }
}

fn run_here(count: usize, task: &(dyn Fn(usize) + Sync)) -> bool {
    let mut ok = true;
    for i in 0..count {
        ok &= catch_unwind(AssertUnwindSafe(|| task(i))).is_ok();
    }
    ok
}

#[cfg(target_os = "emscripten")]
fn pool() -> Option<&'static Pool> {
    None
}

#[cfg(not(target_os = "emscripten"))]
fn pool() -> Option<&'static Pool> {
    use std::sync::OnceLock;
    static POOL: OnceLock<Option<Pool>> = OnceLock::new();
    POOL.get_or_init(Pool::start).as_ref()
}

#[cfg(not(target_os = "emscripten"))]
use imp::Pool;

#[cfg(target_os = "emscripten")]
#[allow(dead_code)] // (never made: the web has no threads)
struct Pool {
    helpers: usize,
}

#[cfg(target_os = "emscripten")]
impl Pool {
    fn run(&self, count: usize, task: &(dyn Fn(usize) + Sync)) -> bool {
        run_here(count, task)
    }
}

#[cfg(not(target_os = "emscripten"))]
mod imp {
    use super::*;
    use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
    use std::sync::{Arc, Condvar, Mutex};

    /// The most threads a job uses: past this the physics groups are too small to share.
    const MOST_THREADS: usize = 8;

    /// One job: the task, how many there are, and the next one to hand out.
    struct Job {
        // The caller's closure, with its lifetime hidden: `Pool::run` waits until every
        // helper has let go of it before returning, so it is alive whenever it is used.
        task: *const (dyn Fn(usize) + Sync + 'static),
        count: usize,
        next: AtomicUsize,
        panicked: AtomicBool,
    }

    // SAFETY: the closure is `Sync`, and the pointer is only used while `run` keeps it alive.
    unsafe impl Send for Job {}
    unsafe impl Sync for Job {}

    impl Job {
        /// Take tasks until there are none left.
        fn work(&self) {
            loop {
                let i = self.next.fetch_add(1, Ordering::Relaxed);
                if i >= self.count {
                    return;
                }
                // SAFETY: see `task` above.
                let task = unsafe { &*self.task };
                if catch_unwind(AssertUnwindSafe(|| task(i))).is_err() {
                    self.panicked.store(true, Ordering::Relaxed);
                }
            }
        }
    }

    struct State {
        round: u64,
        job: Option<Arc<Job>>,
        busy: usize,
    }

    struct Shared {
        state: Mutex<State>,
        start: Condvar,
        finished: Condvar,
    }

    pub(super) struct Pool {
        pub(super) helpers: usize,
        shared: Arc<Shared>,
        one_at_a_time: Mutex<()>,
    }

    impl Pool {
        pub(super) fn start() -> Option<Pool> {
            let cores = std::thread::available_parallelism().map_or(1, |n| n.get());
            let wanted = cores.min(MOST_THREADS).saturating_sub(1);
            if wanted == 0 {
                return None;
            }
            let shared = Arc::new(Shared {
                state: Mutex::new(State {
                    round: 0,
                    job: None,
                    busy: 0,
                }),
                start: Condvar::new(),
                finished: Condvar::new(),
            });
            let mut helpers = 0;
            for n in 0..wanted {
                let s = Arc::clone(&shared);
                let started = std::thread::Builder::new()
                    .name(format!("gb-physics-{n}"))
                    .spawn(move || helper(&s))
                    .is_ok();
                if !started {
                    break;
                }
                helpers += 1;
            }
            if helpers == 0 {
                return None;
            }
            Some(Pool {
                helpers,
                shared,
                one_at_a_time: Mutex::new(()),
            })
        }

        pub(super) fn run(&self, count: usize, task: &(dyn Fn(usize) + Sync)) -> bool {
            // Someone else's job is running: do this one here instead of waiting.
            let Ok(_turn) = self.one_at_a_time.try_lock() else {
                return run_here(count, task);
            };
            // SAFETY: only the lifetime changes; this function doesn't return until no
            // helper holds the job any more (`busy` back to 0 below).
            let task: &'static (dyn Fn(usize) + Sync) = unsafe { std::mem::transmute(task) };
            let job = Arc::new(Job {
                task: task as *const _,
                count,
                next: AtomicUsize::new(0),
                panicked: AtomicBool::new(false),
            });
            {
                let mut st = self.shared.state.lock().unwrap_or_else(|e| e.into_inner());
                st.round += 1;
                st.job = Some(Arc::clone(&job));
                st.busy = self.helpers;
                self.shared.start.notify_all();
            }
            job.work();
            let mut st = self.shared.state.lock().unwrap_or_else(|e| e.into_inner());
            while st.busy > 0 {
                st = self.shared.finished.wait(st).unwrap_or_else(|e| e.into_inner());
            }
            st.job = None;
            !job.panicked.load(Ordering::Relaxed)
        }
    }

    fn helper(shared: &Shared) {
        let mut seen = 0u64;
        loop {
            let job = {
                let mut st = shared.state.lock().unwrap_or_else(|e| e.into_inner());
                while st.round == seen {
                    st = shared.start.wait(st).unwrap_or_else(|e| e.into_inner());
                }
                seen = st.round;
                st.job.clone()
            };
            if let Some(job) = job {
                job.work();
            }
            let mut st = shared.state.lock().unwrap_or_else(|e| e.into_inner());
            st.busy -= 1;
            if st.busy == 0 {
                shared.finished.notify_all();
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicU64, AtomicUsize, Ordering};

    #[test]
    fn every_task_runs_once() {
        for count in [0usize, 1, 2, 7, 100, 1000] {
            let hits: Vec<AtomicU64> = (0..count).map(|_| AtomicU64::new(0)).collect();
            assert!(run(count, &|i| {
                hits[i].fetch_add(1, Ordering::Relaxed);
            }));
            assert!(hits.iter().all(|h| h.load(Ordering::Relaxed) == 1));
        }
    }

    #[test]
    fn a_panic_is_caught_and_the_rest_still_run() {
        let done = AtomicUsize::new(0);
        let ok = run(50, &|i| {
            if i == 13 {
                panic!("test panic");
            }
            done.fetch_add(1, Ordering::Relaxed);
        });
        assert!(!ok);
        assert_eq!(done.load(Ordering::Relaxed), 49);
    }

    #[test]
    fn two_callers_at_once() {
        std::thread::scope(|s| {
            for _ in 0..4 {
                s.spawn(|| {
                    for _ in 0..200 {
                        let sum = AtomicUsize::new(0);
                        assert!(run(64, &|i| {
                            sum.fetch_add(i, Ordering::Relaxed);
                        }));
                        assert_eq!(sum.load(Ordering::Relaxed), 64 * 63 / 2);
                    }
                });
            }
        });
    }
}
