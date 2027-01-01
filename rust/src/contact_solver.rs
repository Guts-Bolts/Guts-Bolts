//! The part of the physics that pushes touching parts apart, on every core.
//!
//! This is the "sequential impulse" loop from `src/scene/RigidBodies.cpp` (step 5,
//! "Solve"): it goes over every contact eight times, each time nudging the two parts'
//! speeds so they stop pushing into each other and rub with the right friction. The
//! C++ loop does all contacts on one core, one after another.
//!
//! The trick that makes several cores give exactly the same answer: parts that don't
//! touch each other (through a chain of loose parts) can't affect each other in that
//! loop. So the contacts are split into groups of parts touching each other ("islands":
//! a tower, a car, a pile), and each group is solved on its own, in the same order the
//! C++ loop would have done it. Every number comes out bit for bit the same as the
//! old loop; only which core works it out changes. (Anchored parts never move in the
//! loop, so they don't join groups together.)
//!
//! Joints (welds, hinges, ropes...) stay in C++ for now. The C++ loop does them after
//! the contacts in every pass, so a group with a jointed part is solved one pass at a
//! time and the C++ side does the joints in between (`joint_pass`). A group with no
//! jointed part does all eight passes at once.
//!
//! The arithmetic copies glm's exactly (the same operations in the same order, never
//! fused), which is what keeps the results identical.

use crate::workers;

/// A 3-number vector with glm's arithmetic.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct V3(pub [f32; 3]);

impl V3 {
    #[inline(always)]
    fn add(self, o: V3) -> V3 {
        V3([self.0[0] + o.0[0], self.0[1] + o.0[1], self.0[2] + o.0[2]])
    }
    #[inline(always)]
    fn sub(self, o: V3) -> V3 {
        V3([self.0[0] - o.0[0], self.0[1] - o.0[1], self.0[2] - o.0[2]])
    }
    #[inline(always)]
    fn scale(self, s: f32) -> V3 {
        V3([self.0[0] * s, self.0[1] * s, self.0[2] * s])
    }
    #[inline(always)]
    fn neg(self) -> V3 {
        V3([-self.0[0], -self.0[1], -self.0[2]])
    }
    /// glm::dot: the three products, then (x + y) + z.
    #[inline(always)]
    fn dot(self, o: V3) -> f32 {
        let (x, y, z) = (self.0[0] * o.0[0], self.0[1] * o.0[1], self.0[2] * o.0[2]);
        x + y + z
    }
    /// glm::cross.
    #[inline(always)]
    fn cross(self, y: V3) -> V3 {
        let x = self.0;
        let y = y.0;
        V3([
            x[1] * y[2] - y[1] * x[2],
            x[2] * y[0] - y[2] * x[0],
            x[0] * y[1] - y[0] * x[1],
        ])
    }
}

/// glm::mat3 times a vector (`m` column by column, as glm keeps it).
#[inline(always)]
fn mat_mul(m: &[f32; 9], v: V3) -> V3 {
    let v = v.0;
    V3([
        m[0] * v[0] + m[3] * v[1] + m[6] * v[2],
        m[1] * v[0] + m[4] * v[1] + m[7] * v[2],
        m[2] * v[0] + m[5] * v[1] + m[8] * v[2],
    ])
}

/// std::max(x, 0.0f)
#[inline(always)]
fn max0(x: f32) -> f32 {
    if x < 0.0 {
        0.0
    } else {
        x
    }
}

/// std::clamp(v, lo, hi)
#[inline(always)]
fn clamp(v: f32, lo: f32, hi: f32) -> f32 {
    if v < lo {
        lo
    } else if hi < v {
        hi
    } else {
        v
    }
}

/// One part, as the solver sees it (`GbSolverBody` in gb_rust.h).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct SolverBody {
    /// How fast it moves.
    pub v: [f32; 3],
    /// How fast it spins.
    pub w: [f32; 3],
    /// 1 / mass (0 for an anchored part).
    pub inv_mass: f32,
    /// How hard it is to spin, turned the way the part is turned (glm::mat3, column by column).
    pub inv_inertia: [f32; 9],
    /// Nonzero if it moves (anchored parts never do).
    pub dynamic: i32,
    /// Nonzero if a joint holds it (the C++ side moves it between passes).
    pub in_joint: i32,
}

/// One touching point between two parts (`GbSolverContact` in gb_rust.h).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct SolverContact {
    /// The part pushed along `n`.
    pub a: i32,
    /// The other part.
    pub b: i32,
    /// From each part's middle to the touching point.
    pub ra: [f32; 3],
    /// (see `ra`)
    pub rb: [f32; 3],
    /// Which way `a` is pushed.
    pub n: [f32; 3],
    /// The two rubbing directions.
    pub t1: [f32; 3],
    /// (see `t1`)
    pub t2: [f32; 3],
    /// How the parts' masses resist a push along n, t1 and t2.
    pub k_n: f32,
    /// (see `k_n`)
    pub k_t1: f32,
    /// (see `k_n`)
    pub k_t2: f32,
    /// The speed apart this contact aims for (to undo overlap, or bounce).
    pub bias: f32,
    /// Friction.
    pub mu: f32,
    /// How hard it has pushed so far (in and out).
    pub jn: f32,
    /// How hard it has rubbed so far.
    pub jt1: f32,
    /// (see `jt1`)
    pub jt2: f32,
}

/// Why a solve didn't happen.
#[derive(Debug, PartialEq, Eq)]
pub enum SolveError {
    /// A contact names a part that isn't there, or touches a part with itself.
    BadContact,
    /// Something went wrong on a helper thread (a bug); the speeds may be half done.
    Internal,
}

/// The parts' speeds, shared by the threads. Each group's parts are only ever touched
/// by the thread solving that group (anchored parts are only read), so no two threads
/// write the same part.
struct Shared {
    bodies: *mut SolverBody,
    contacts: *mut SolverContact,
}

// SAFETY: see above; the groups split the moving parts and the contacts between threads.
unsafe impl Sync for Shared {}

impl Shared {
    /// Solve contact `ci` once.
    ///
    /// # Safety
    /// As [`solve_one`]: this thread must be the only one solving `ci`'s group.
    #[inline(always)]
    unsafe fn solve(&self, ci: u32) {
        // SAFETY: passed on from the caller.
        unsafe { solve_one(self.bodies, &mut *self.contacts.add(ci as usize)) }
    }
}

/// applyImpulse in RigidBodies.cpp.
#[inline(always)]
fn apply(b: &mut SolverBody, r: V3, j: V3) {
    if b.dynamic == 0 {
        return;
    }
    let v = V3(b.v).add(j.scale(b.inv_mass));
    b.v = v.0;
    let w = V3(b.w).add(mat_mul(&b.inv_inertia, r.cross(j)));
    b.w = w.0;
}

/// Body::velocityAt(c.p): v + w x (p - pos), and p - pos is exactly `ra` (or `rb`).
#[inline(always)]
fn velocity_at(b: &SolverBody, r: V3) -> V3 {
    V3(b.v).add(V3(b.w).cross(r))
}

/// One pass over one contact: the body of the C++ loop, line for line.
///
/// # Safety
/// `c.a` and `c.b` must be two different, valid parts, and no other thread may be
/// touching either of them unless it is anchored (anchored parts are only read here).
#[inline(always)]
unsafe fn solve_one(bodies: *mut SolverBody, c: &mut SolverContact) {
    // SAFETY: the caller promises both are valid; a moving one is this thread's alone,
    // and an anchored one is never written by anyone during the solve.
    let (pa, pb) = unsafe { (bodies.add(c.a as usize), bodies.add(c.b as usize)) };
    let (mut a, mut b) = unsafe { (pa.read(), pb.read()) };
    let (ra, rb, n) = (V3(c.ra), V3(c.rb), V3(c.n));
    let vrel = velocity_at(&a, ra).sub(velocity_at(&b, rb));
    let vn = vrel.dot(n);
    let mut dj = (c.bias - vn) / c.k_n;
    let old = c.jn;
    c.jn = max0(old + dj);
    dj = c.jn - old;
    apply(&mut a, ra, n.scale(dj));
    apply(&mut b, rb, n.neg().scale(dj));

    let max_f = c.mu * c.jn;
    for t in 0..2 {
        let (tn, k) = if t == 0 { (V3(c.t1), c.k_t1) } else { (V3(c.t2), c.k_t2) };
        let acc = if t == 0 { &mut c.jt1 } else { &mut c.jt2 };
        let vrel = velocity_at(&a, ra).sub(velocity_at(&b, rb));
        let mut djt = -vrel.dot(tn) / k;
        let o2 = *acc;
        *acc = clamp(o2 + djt, -max_f, max_f);
        djt = *acc - o2;
        apply(&mut a, ra, tn.scale(djt));
        apply(&mut b, rb, tn.neg().scale(djt));
    }
    // SAFETY: as above; only moving parts change, and they are this thread's.
    unsafe {
        if a.dynamic != 0 {
            pa.write(a);
        }
        if b.dynamic != 0 {
            pb.write(b);
        }
    }
}

/// The contacts split into groups of parts touching each other.
pub struct Plan {
    /// Contact numbers, group by group, each group in the original order.
    order: Vec<u32>,
    /// Where each group starts in `order` (one more entry at the end).
    starts: Vec<u32>,
    /// Groups with a jointed part (solved one pass at a time).
    tied: Vec<u32>,
    /// Groups without (all passes at once).
    free: Vec<u32>,
}

impl Plan {
    /// How many groups there are.
    pub fn groups(&self) -> usize {
        self.starts.len().saturating_sub(1)
    }

    fn group(&self, g: u32) -> &[u32] {
        &self.order[self.starts[g as usize] as usize..self.starts[g as usize + 1] as usize]
    }
}

fn find(link: &mut [u32], mut i: u32) -> u32 {
    while link[i as usize] != i {
        let up = link[link[i as usize] as usize];
        link[i as usize] = up;
        i = up;
    }
    i
}

/// Split `contacts` into groups. Fails if a contact names a missing part or touches
/// a part with itself.
pub fn plan(bodies: &[SolverBody], contacts: &[SolverContact]) -> Result<Plan, SolveError> {
    let n = bodies.len();
    if n > u32::MAX as usize - 1 || contacts.len() > u32::MAX as usize - 1 {
        return Err(SolveError::BadContact);
    }
    let mut link: Vec<u32> = (0..n as u32).collect();
    for c in contacts {
        let (a, b) = (c.a, c.b);
        if a < 0 || b < 0 || a as usize >= n || b as usize >= n || a == b {
            return Err(SolveError::BadContact);
        }
        let (da, db) = (bodies[a as usize].dynamic != 0, bodies[b as usize].dynamic != 0);
        if da && db {
            let (ta, tb) = (find(&mut link, a as u32), find(&mut link, b as u32));
            if ta != tb {
                link[ta.max(tb) as usize] = ta.min(tb);
            }
        }
    }
    // Number the groups in the order their first contact comes.
    const NONE: u32 = u32::MAX;
    let mut group_of_root = vec![NONE; n];
    let mut contact_group = Vec::with_capacity(contacts.len());
    let mut sizes: Vec<u32> = Vec::new();
    let mut tied_flag: Vec<bool> = Vec::new();
    for c in contacts {
        // The moving one of the two decides the group (both, if both move: same group).
        let key = if bodies[c.a as usize].dynamic != 0 { c.a } else { c.b } as u32;
        let root = find(&mut link, key) as usize;
        if group_of_root[root] == NONE {
            group_of_root[root] = sizes.len() as u32;
            sizes.push(0);
            tied_flag.push(false);
        }
        let g = group_of_root[root];
        sizes[g as usize] += 1;
        let jointed = |i: i32| {
            let b = &bodies[i as usize];
            b.dynamic != 0 && b.in_joint != 0
        };
        if jointed(c.a) || jointed(c.b) {
            tied_flag[g as usize] = true;
        }
        contact_group.push(g);
    }
    let mut starts = Vec::with_capacity(sizes.len() + 1);
    let mut at = 0u32;
    for &s in &sizes {
        starts.push(at);
        at += s;
    }
    starts.push(at);
    let mut fill: Vec<u32> = starts[..sizes.len()].to_vec();
    let mut order = vec![0u32; contacts.len()];
    for (i, &g) in contact_group.iter().enumerate() {
        order[fill[g as usize] as usize] = i as u32;
        fill[g as usize] += 1;
    }
    // Biggest groups first, so one huge group doesn't start last and hold everyone up.
    let mut by_size: Vec<u32> = (0..sizes.len() as u32).collect();
    by_size.sort_by_key(|&g| std::cmp::Reverse(sizes[g as usize]));
    let (tied, free) = by_size.into_iter().partition(|&g| tied_flag[g as usize]);
    Ok(Plan {
        order,
        starts,
        tied,
        free,
    })
}

/// Below this many contacts a batch of groups is too little work to hand to another thread.
const BATCH_CONTACTS: usize = 256;

/// Groups (in `list`) packed into batches of about `BATCH_CONTACTS` contacts each.
fn batches(plan: &Plan, list: &[u32]) -> Vec<(usize, usize)> {
    let mut out = Vec::new();
    let mut from = 0;
    let mut size = 0;
    for (i, &g) in list.iter().enumerate() {
        size += plan.group(g).len();
        if size >= BATCH_CONTACTS {
            out.push((from, i + 1));
            from = i + 1;
            size = 0;
        }
    }
    if from < list.len() {
        out.push((from, list.len()));
    }
    out
}

/// Solve the contacts: `passes` passes, exactly like the C++ loop, with `joint_pass(p)`
/// called after the contacts of pass `p` (where the C++ side does its joints, moving
/// the jointed parts' speeds in `bodies`). Below `threads_from` contacts, everything
/// runs on this thread (the answer is the same either way).
///
/// # Safety
/// `joint_pass` may change `bodies` (only through the same pointer) and nothing else
/// the solver uses, and must not unwind.
pub unsafe fn solve(
    bodies: *mut SolverBody,
    body_count: usize,
    contacts: *mut SolverContact,
    contact_count: usize,
    passes: u32,
    threads_from: usize,
    joint_pass: &mut dyn FnMut(u32),
) -> Result<(), SolveError> {
    let plan = {
        // SAFETY: the caller hands over both arrays for the whole call; these borrows end here.
        let (b, c) = unsafe {
            (
                std::slice::from_raw_parts(bodies, body_count),
                std::slice::from_raw_parts(contacts, contact_count),
            )
        };
        plan(b, c)?
    };
    let shared = &Shared { bodies, contacts };
    let spread = contact_count >= threads_from && workers::threads() > 1;
    let solve_groups = |list: &[u32], passes: std::ops::Range<u32>| -> bool {
        let run_batch = |(from, to): (usize, usize)| {
            for &g in &list[from..to] {
                let group = plan.group(g);
                for _ in passes.clone() {
                    for &ci in group {
                        // SAFETY: each contact and each moving part belongs to one group,
                        // and each group to one batch, so this thread is the only one here.
                        unsafe { shared.solve(ci) };
                    }
                }
            }
        };
        let work = batches(&plan, list);
        if spread && work.len() > 1 {
            workers::run(work.len(), &|i| run_batch(work[i]))
        } else {
            work.into_iter().for_each(run_batch);
            true
        }
    };
    if passes == 0 {
        return Ok(());
    }
    // Groups without joints: every pass at once (they never meet the joints), alongside
    // the jointed groups' first pass.
    if !solve_groups(&plan.free, 0..passes) {
        return Err(SolveError::Internal);
    }
    if !solve_groups(&plan.tied, 0..1) {
        return Err(SolveError::Internal);
    }
    joint_pass(0);
    for p in 1..passes {
        if !solve_groups(&plan.tied, p..p + 1) {
            return Err(SolveError::Internal);
        }
        joint_pass(p);
    }
    Ok(())
}

/// The old way: every contact in order, one core. For the tests to compare against.
pub fn solve_in_order(
    bodies: &mut [SolverBody],
    contacts: &mut [SolverContact],
    passes: u32,
    joint_pass: &mut dyn FnMut(&mut [SolverBody], u32),
) {
    for p in 0..passes {
        for c in contacts.iter_mut() {
            assert!(c.a != c.b && (c.a as usize) < bodies.len() && (c.b as usize) < bodies.len());
            // SAFETY: indices checked just above; one thread.
            unsafe { solve_one(bodies.as_mut_ptr(), c) };
        }
        joint_pass(bodies, p);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A tiny random number maker (no crates), the same every run.
    struct Rng(u64);
    impl Rng {
        fn next(&mut self) -> u32 {
            self.0 ^= self.0 << 13;
            self.0 ^= self.0 >> 7;
            self.0 ^= self.0 << 17;
            (self.0 >> 16) as u32
        }
        fn f(&mut self, lo: f32, hi: f32) -> f32 {
            lo + (hi - lo) * (self.next() % 10_000) as f32 / 10_000.0
        }
        fn v(&mut self, s: f32) -> [f32; 3] {
            [self.f(-s, s), self.f(-s, s), self.f(-s, s)]
        }
    }

    fn world(seed: u64, parts: usize, contacts: usize, cluster: usize) -> (Vec<SolverBody>, Vec<SolverContact>) {
        let mut r = Rng(seed | 1);
        let mut bodies: Vec<SolverBody> = (0..parts)
            .map(|i| {
                let dynamic = i % 9 != 0;
                let inv = r.f(0.1, 2.0);
                SolverBody {
                    v: r.v(3.0),
                    w: r.v(2.0),
                    inv_mass: if dynamic { inv } else { 0.0 },
                    inv_inertia: [inv, 0.01, 0.0, 0.01, inv * 1.5, 0.02, 0.0, 0.02, inv * 0.7],
                    dynamic: dynamic as i32,
                    in_joint: (dynamic && r.next() % 13 == 0) as i32,
                }
            })
            .collect();
        bodies[0].v = [0.5, 0.0, 0.0]; // an anchored conveyor belt
        let cs = (0..contacts)
            .map(|_| {
                // Mostly within a cluster (separate groups), sometimes on anchored part 0.
                let base = (r.next() as usize % (parts / cluster)) * cluster;
                let mut a = base + r.next() as usize % cluster;
                if bodies[a].dynamic == 0 {
                    a = (a + 1) % parts;
                }
                let mut b = if r.next() % 4 == 0 {
                    0
                } else {
                    base + r.next() as usize % cluster
                };
                if b == a {
                    b = (b + 1) % parts;
                }
                if bodies[a].dynamic == 0 && bodies[b].dynamic == 0 {
                    b = (a + 1) % parts;
                    if bodies[b].dynamic == 0 {
                        b = (a + 2) % parts;
                    }
                }
                SolverContact {
                    a: a as i32,
                    b: b as i32,
                    ra: r.v(1.0),
                    rb: r.v(1.0),
                    n: [0.0, 1.0, 0.0],
                    t1: [1.0, 0.0, 0.0],
                    t2: [0.0, 0.0, 1.0],
                    k_n: r.f(0.5, 3.0),
                    k_t1: r.f(0.5, 3.0),
                    k_t2: r.f(0.5, 3.0),
                    bias: r.f(0.0, 0.5),
                    mu: r.f(0.2, 0.9),
                    jn: r.f(0.0, 0.3),
                    jt1: 0.0,
                    jt2: 0.0,
                }
            })
            .collect();
        (bodies, cs)
    }

    /// A stand-in for the C++ joints: something that changes the jointed parts' speeds
    /// in a way that depends on everything before it.
    fn joints(bodies: &mut [SolverBody], pass: u32) {
        let mut carry = pass as f32 * 0.01;
        for b in bodies.iter_mut().filter(|b| b.dynamic != 0 && b.in_joint != 0) {
            b.v[1] = b.v[1] * 0.9 + carry;
            carry = b.w[0] * 0.001;
        }
    }

    fn bits(bodies: &[SolverBody], contacts: &[SolverContact]) -> Vec<u32> {
        let mut out = Vec::new();
        for b in bodies {
            out.extend(b.v.iter().chain(b.w.iter()).map(|x| x.to_bits()));
        }
        for c in contacts {
            out.extend([c.jn, c.jt1, c.jt2].iter().map(|x| x.to_bits()));
        }
        out
    }

    #[test]
    fn same_answer_as_one_core_bit_for_bit() {
        for (seed, parts, count, cluster) in [
            (1, 30, 60, 5),
            (2, 400, 3000, 8),
            (3, 2000, 9000, 20),
            (4, 50, 400, 50),
            (5, 9, 0, 3),
        ] {
            let (mut b1, mut c1) = world(seed, parts, count, cluster);
            let (mut b2, mut c2) = (b1.clone(), c1.clone());
            solve_in_order(&mut b1, &mut c1, 8, &mut joints);
            let bp = b2.as_mut_ptr();
            let n = b2.len();
            // SAFETY: `bp` stays valid; the joint pass only touches the bodies.
            let result = unsafe {
                solve(bp, n, c2.as_mut_ptr(), c2.len(), 8, 0, &mut |p| {
                    joints(std::slice::from_raw_parts_mut(bp, n), p)
                })
            };
            assert_eq!(result, Ok(()));
            assert_eq!(bits(&b1, &c1), bits(&b2, &c2), "seed {seed}");
        }
    }

    #[test]
    fn groups_split_where_parts_dont_touch() {
        let body = |dynamic| SolverBody {
            dynamic,
            inv_mass: 1.0,
            ..Default::default()
        };
        let bodies = vec![body(0), body(1), body(1), body(1), body(1)];
        let c = |a, b| SolverContact {
            a,
            b,
            ..Default::default()
        };
        // 1-2 touch, 3-4 touch, and both stand on anchored 0: two groups, not one.
        let p = plan(&bodies, &[c(1, 0), c(3, 4), c(1, 2), c(0, 3)]).unwrap();
        assert_eq!(p.groups(), 2);
        assert_eq!(p.order, vec![0, 2, 1, 3]);
    }

    #[test]
    fn bad_contacts_are_refused_before_anything_moves() {
        let mut bodies = vec![
            SolverBody {
                dynamic: 1,
                inv_mass: 1.0,
                v: [1.0, 2.0, 3.0],
                ..Default::default()
            };
            3
        ];
        for (a, b) in [(0, 3), (-1, 0), (1, 1)] {
            let mut cs = vec![SolverContact {
                a: 0,
                b: 1,
                k_n: 1.0,
                k_t1: 1.0,
                k_t2: 1.0,
                ..Default::default()
            }];
            cs.push(SolverContact {
                a,
                b,
                ..Default::default()
            });
            // SAFETY: valid arrays.
            let r = unsafe { solve(bodies.as_mut_ptr(), 3, cs.as_mut_ptr(), 2, 8, 0, &mut |_| {}) };
            assert_eq!(r, Err(SolveError::BadContact));
            assert_eq!(bodies[0].v, [1.0, 2.0, 3.0]);
        }
        bodies[0].v = [0.0; 3];
    }
}
