-- Supabase migration version 20261207203000.
-- Weekly active people for the Staff page's Numbers tab (worker/active.js).
-- One row per person per day per kind of action (played, made, posted, traded, watched,
-- joined). A website visit alone never makes a row.
-- Privacy: `who` is a salted hash made by the Worker. The salt never leaves the Worker, so
-- nobody with only this table can tell who a row belongs to. Rows older than 400 days are
-- thrown away (gb_trim_active_days), and deleting an account deletes its rows.
-- Only the Worker (service_role) can touch it; the browser can't read or write it.

create table if not exists public.gb_active_days (
  id text primary key check (char_length(id) <= 80),
  day date not null,
  kind text not null check (kind in ('played', 'made', 'posted', 'traded', 'watched', 'joined')),
  who text not null check (who ~ '^[a-f0-9]{40}$')
);
create index if not exists gb_active_days_day_idx on public.gb_active_days (day, who);
create index if not exists gb_active_days_who_idx on public.gb_active_days (who, day);
alter table public.gb_active_days enable row level security;
revoke all on table public.gb_active_days from anon, authenticated, service_role;
grant select, insert, delete on table public.gb_active_days to service_role;

-- The numbers (all days in UTC; "this week" = the last 7 days, today included):
--   today / week / month: people active today, in the last 7 days, in the last 30 days
--   lastWeek: people active in the 7 days before that
--   kinds: {played: n, ...} people who did each kind this week
--   weeks: [{end: 'YYYY-MM-DD', active}] 12 weeks back, oldest first
--   cameBack: {base, back} of last week's people, how many were active again this week
--   newThisWeek: people whose first active day is in the last 7 days
--   d1 / d7 / d30: {base, back} of people whose first day was long enough ago, how many
--     were active again 1 / 7 / 30 days after it (base = up to a week of first days)
create or replace function public.gb_active_numbers()
returns jsonb
language sql stable
set search_path = ''
as $$
  with t as (select (now() at time zone 'utc')::date as d),
  a as (select x.day, x.kind, x.who from public.gb_active_days x, t where x.day > t.d - 84),
  firsts as (select f.who, min(f.day) as first_day from public.gb_active_days f group by f.who),
  back as (
    select n.k,
           count(*) as base,
           count(*) filter (where exists (select 1 from public.gb_active_days r
                                          where r.who = firsts.who and r.day = firsts.first_day + n.k)) as came
    from firsts, t, (values (1), (7), (30)) n(k)
    where firsts.first_day between t.d - n.k - 6 and t.d - n.k
    group by n.k
  )
  select jsonb_build_object(
    'today', (select count(distinct a.who) from a, t where a.day = t.d),
    'week', (select count(distinct a.who) from a, t where a.day > t.d - 7),
    'month', (select count(distinct a.who) from a, t where a.day > t.d - 30),
    'lastWeek', (select count(distinct a.who) from a, t where a.day > t.d - 14 and a.day <= t.d - 7),
    'kinds', coalesce((select jsonb_object_agg(k.kind, k.n) from
               (select a.kind, count(distinct a.who) as n from a, t where a.day > t.d - 7 group by a.kind) k), '{}'::jsonb),
    'weeks', (select jsonb_agg(jsonb_build_object('end', to_char(t.d - 7 * w.w, 'YYYY-MM-DD'),
                'active', (select count(distinct a.who) from a where a.day > t.d - 7 * w.w - 7 and a.day <= t.d - 7 * w.w))
              order by w.w desc)
              from t, generate_series(0, 11) w(w)),
    'cameBack', (select jsonb_build_object('base', count(*), 'back', count(*) filter (where exists (
                   select 1 from a, t where a.who = lw.who and a.day > t.d - 7)))
                 from (select distinct a.who from a, t where a.day > t.d - 14 and a.day <= t.d - 7) lw),
    'newThisWeek', (select count(*) from firsts, t where firsts.first_day > t.d - 7),
    'd1', coalesce((select jsonb_build_object('base', b.base, 'back', b.came) from back b where b.k = 1), '{"base":0,"back":0}'::jsonb),
    'd7', coalesce((select jsonb_build_object('base', b.base, 'back', b.came) from back b where b.k = 7), '{"base":0,"back":0}'::jsonb),
    'd30', coalesce((select jsonb_build_object('base', b.base, 'back', b.came) from back b where b.k = 30), '{"base":0,"back":0}'::jsonb)
  );
$$;
revoke all on function public.gb_active_numbers() from public, anon, authenticated;
grant execute on function public.gb_active_numbers() to service_role;

-- Throw away rows older than p_keep_days (at least 60, at most 800). Answers how many went.
create or replace function public.gb_trim_active_days(p_keep_days int default 400)
returns int
language sql volatile
set search_path = ''
as $$
  with gone as (
    delete from public.gb_active_days
    where day < (now() at time zone 'utc')::date - least(greatest(coalesce(p_keep_days, 400), 60), 800)
    returning 1
  )
  select count(*)::int from gone;
$$;
revoke all on function public.gb_trim_active_days(int) from public, anon, authenticated;
grant execute on function public.gb_trim_active_days(int) to service_role;
