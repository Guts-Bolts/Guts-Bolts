//! The C interface to [`crate::contact_solver`] (`gb_contact_solve` in `include/gb_rust.h`).

use crate::contact_solver::{solve, SolveError, SolverBody, SolverContact};
use crate::ffi::{guard, GB_RUST_BAD_INPUT, GB_RUST_INTERNAL, GB_RUST_OK};
use crate::workers;
use std::ffi::c_void;

/// The C++ side's joint pass: called with `ctx` and the pass number after the contacts of
/// that pass. It reads and writes the jointed parts' speeds in the bodies array.
pub type GbJointPass = Option<unsafe extern "C" fn(ctx: *mut c_void, pass: i32)>;

/// Solve the contacts (see [`crate::contact_solver`]): `passes` passes over every contact,
/// calling `joint_pass(ctx, p)` after each pass's contacts (if it isn't null). Below
/// `threads_from` contacts everything stays on the calling thread.
///
/// Returns GB_RUST_OK; GB_RUST_BAD_INPUT (null pointers, or a contact naming a missing part
/// or the same part twice: nothing was changed); or GB_RUST_INTERNAL (a bug: speeds may be
/// half solved).
///
/// # Safety
/// `bodies` and `contacts` must point at `body_count` and `contact_count` writable entries
/// (or be null with a count of 0) that nothing else uses during the call except
/// `joint_pass`, which may change the bodies' speeds and must not unwind.
#[no_mangle]
pub unsafe extern "C" fn gb_contact_solve(
    bodies: *mut SolverBody,
    body_count: usize,
    contacts: *mut SolverContact,
    contact_count: usize,
    passes: i32,
    threads_from: usize,
    joint_pass: GbJointPass,
    ctx: *mut c_void,
) -> i32 {
    // (The joint pass runs inside the guard but never unwinds: the caller promises.)
    let ctx = ctx as usize;
    guard(move || {
        if (bodies.is_null() && body_count > 0) || (contacts.is_null() && contact_count > 0) || passes < 0 {
            return GB_RUST_BAD_INPUT;
        }
        if contact_count == 0 && body_count == 0 && joint_pass.is_none() {
            return GB_RUST_OK;
        }
        // A null pointer with nothing in it: use a dangling but aligned one (never read).
        let bodies = if bodies.is_null() {
            std::ptr::NonNull::dangling().as_ptr()
        } else {
            bodies
        };
        let contacts = if contacts.is_null() {
            std::ptr::NonNull::dangling().as_ptr()
        } else {
            contacts
        };
        let mut pass = |p: u32| {
            if let Some(f) = joint_pass {
                // SAFETY: the caller's callback, with the caller's context.
                unsafe { f(ctx as *mut c_void, p as i32) }
            }
        };
        // SAFETY: the caller promises the arrays and the callback are as described above.
        match unsafe {
            solve(
                bodies,
                body_count,
                contacts,
                contact_count,
                passes as u32,
                threads_from,
                &mut pass,
            )
        } {
            Ok(()) => GB_RUST_OK,
            Err(SolveError::BadContact) => GB_RUST_BAD_INPUT,
            Err(SolveError::Internal) => GB_RUST_INTERNAL,
        }
    })
}

/// How many threads (the calling one included) the solver can use on this device.
#[no_mangle]
pub extern "C" fn gb_contact_solver_threads() -> i32 {
    workers::threads() as i32
}

#[cfg(test)]
mod tests {
    use super::*;

    unsafe extern "C" fn count(ctx: *mut c_void, pass: i32) {
        // SAFETY: the test passes a pointer to a Vec<i32>.
        unsafe { (*(ctx as *mut Vec<i32>)).push(pass) };
    }

    #[test]
    fn joint_pass_after_every_pass() {
        let mut bodies = [
            SolverBody {
                dynamic: 1,
                inv_mass: 1.0,
                ..Default::default()
            },
            SolverBody::default(),
        ];
        let mut cs = [SolverContact {
            a: 0,
            b: 1,
            n: [0.0, 1.0, 0.0],
            k_n: 1.0,
            k_t1: 1.0,
            k_t2: 1.0,
            bias: 1.0,
            ..Default::default()
        }];
        let mut seen: Vec<i32> = Vec::new();
        // SAFETY: valid arrays and callback.
        let r = unsafe {
            gb_contact_solve(
                bodies.as_mut_ptr(),
                2,
                cs.as_mut_ptr(),
                1,
                8,
                0,
                Some(count),
                &mut seen as *mut Vec<i32> as *mut c_void,
            )
        };
        assert_eq!(r, GB_RUST_OK);
        assert_eq!(seen, (0..8).collect::<Vec<_>>());
        assert!(bodies[0].v[1] > 0.0 && cs[0].jn > 0.0);
        assert_eq!(bodies[1].v, [0.0; 3]); // the anchored one never moves
    }

    #[test]
    fn null_pointers_are_refused() {
        // SAFETY: null pointers with counts are what's being checked.
        unsafe {
            assert_eq!(
                gb_contact_solve(
                    std::ptr::null_mut(),
                    3,
                    std::ptr::null_mut(),
                    0,
                    8,
                    0,
                    None,
                    std::ptr::null_mut()
                ),
                GB_RUST_BAD_INPUT
            );
            assert_eq!(
                gb_contact_solve(
                    std::ptr::null_mut(),
                    0,
                    std::ptr::null_mut(),
                    0,
                    8,
                    0,
                    None,
                    std::ptr::null_mut()
                ),
                GB_RUST_OK
            );
        }
        assert!(gb_contact_solver_threads() >= 1);
    }
}
