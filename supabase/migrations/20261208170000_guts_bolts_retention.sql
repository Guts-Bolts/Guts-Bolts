-- Supabase migration version 20261208170000.
-- Come-back numbers (retention) for the Staff page's Numbers tab (worker/active.js).
-- Of the people who signed up on a day, how many came back and DID something (see
-- gb_active_days) 1, 7 and 30 days later.
-- Why a sign-up table: gb_active_days only knows the first day someone did something since
-- counting started, so everyone who signed up before that would look brand new. This table
-- gets one row when an account is made, so only real new people are counted.
-- Privacy: `who` is the same salted hash as gb_active_days (made by the Worker; the salt never
-- leaves it). Only counts ever come out. Rows older than 400 days are thrown away, and
-- deleting an account deletes its row. Only the Worker (service_role) can touch it.

create table if not exists public.gb_signup_days (
  id text primary key check (id ~ '^[a-f0-9]{40}$'),   -- the same as `who`: one row a person
  day date not null,
  who text not null check (who ~ '^[a-f0-9]{40}$')
);
create index if not exists gb_signup_days_day_idx on public.gb_signup_days (day, who);
alter table public.gb_signup_days enable row level security;
revoke all on table public.gb_signup_days from anon, authenticated, service_role;
grant select, insert, delete on table public.gb_signup_days to service_role;

-- The numbers (all days in UTC). A person's day N only counts once that day is over, so a
-- number never goes down just because the day isn't finished yet.
--   today: today's date; since: the first sign-up day counted (null = none yet)
--   d1 / d7 / d30: {base, back}: of the people who signed up in the 4 weeks before their
--     day N was over, how many did something again on day N
--   weeks: [{from, to, joined, d1, d7, d30}] the last 12 weeks of sign-ups, oldest first;
--     each dN is {base, back}, base 0 while it's too soon to tell
create or replace function public.gb_retention_numbers()
returns jsonb
language sql stable
set search_path = ''
as $$
  with t as (select (now() at time zone 'utc')::date as d),
  p as (
    select s.who, s.day,
           exists (select 1 from public.gb_active_days a where a.who = s.who and a.day = s.day + 1) as b1,
           exists (select 1 from public.gb_active_days a where a.who = s.who and a.day = s.day + 7) as b7,
           exists (select 1 from public.gb_active_days a where a.who = s.who and a.day = s.day + 30) as b30
    from public.gb_signup_days s, t
    where s.day > t.d - 90
  ),
  wk as (select w.w, t.d - 7 * w.w - 6 as first_day, t.d - 7 * w.w as last_day from t, generate_series(0, 11) w(w))
  select jsonb_build_object(
    'today', to_char(t.d, 'YYYY-MM-DD'),
    'since', (select to_char(min(s.day), 'YYYY-MM-DD') from public.gb_signup_days s),
    'd1', (select jsonb_build_object('base', count(*), 'back', count(*) filter (where p.b1))
           from p where p.day between t.d - 1 - 28 and t.d - 2),
    'd7', (select jsonb_build_object('base', count(*), 'back', count(*) filter (where p.b7))
           from p where p.day between t.d - 7 - 28 and t.d - 8),
    'd30', (select jsonb_build_object('base', count(*), 'back', count(*) filter (where p.b30))
            from p where p.day between t.d - 30 - 28 and t.d - 31),
    'weeks', (select jsonb_agg(jsonb_build_object(
                'from', to_char(wk.first_day, 'YYYY-MM-DD'),
                'to', to_char(wk.last_day, 'YYYY-MM-DD'),
                'joined', (select count(*) from p where p.day between wk.first_day and wk.last_day),
                'd1', (select jsonb_build_object('base', count(*), 'back', count(*) filter (where p.b1))
                       from p where p.day between wk.first_day and wk.last_day and p.day + 1 < t.d),
                'd7', (select jsonb_build_object('base', count(*), 'back', count(*) filter (where p.b7))
                       from p where p.day between wk.first_day and wk.last_day and p.day + 7 < t.d),
                'd30', (select jsonb_build_object('base', count(*), 'back', count(*) filter (where p.b30))
                        from p where p.day between wk.first_day and wk.last_day and p.day + 30 < t.d))
              order by wk.w desc) from wk)
  )
  from t;
$$;
revoke all on function public.gb_retention_numbers() from public, anon, authenticated;
grant execute on function public.gb_retention_numbers() to service_role;

-- The daily trim now also throws away old sign-up rows (same limits as before). Answers how
-- many active-day rows went, like it always did.
create or replace function public.gb_trim_active_days(p_keep_days int default 400)
returns int
language sql volatile
set search_path = ''
as $$
  with keep as (select (now() at time zone 'utc')::date - least(greatest(coalesce(p_keep_days, 400), 60), 800) as d),
  gone_signups as (
    delete from public.gb_signup_days s using keep where s.day < keep.d
    returning 1
  ),
  gone as (
    delete from public.gb_active_days a using keep where a.day < keep.d
    returning 1
  )
  select count(*)::int from gone;   -- (Postgres always runs gone_signups too)
$$;
revoke all on function public.gb_trim_active_days(int) from public, anon, authenticated;
grant execute on function public.gb_trim_active_days(int) to service_role;
