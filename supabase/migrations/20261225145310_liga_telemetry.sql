-- Keep this schema out of the Data API. Only the server-side function can call these RPCs.
create schema liga_private;
revoke all on schema liga_private from public, anon, authenticated;
grant usage on schema liga_private to service_role;
create table liga_private.keys (
  purpose text primary key check (purpose in ('ingest','admin')),
  fingerprint text unique not null check (fingerprint ~ '^[0-9a-f]{64}$')
);
create table liga_private.events (
  id text primary key check (id ~ '^[0-9a-f]{32}$'),
  received timestamptz not null default now(),
  data jsonb not null check (jsonb_typeof(data) = 'object' and octet_length(data::text) <= 20000)
);
create index liga_events_time on liga_private.events(received);
create index liga_events_attempt on liga_private.events((data->>'attempt'), (data->>'build'));
create table liga_private.quota (
  fingerprint text not null, bucket timestamptz not null, hits integer not null,
  primary key (fingerprint,bucket)
);
create table liga_private.daily (
  day date not null, version text not null, build text not null, mode int not null, totals jsonb not null,
  primary key(day,version,build,mode)
);
alter table liga_private.keys enable row level security;
alter table liga_private.events enable row level security;
alter table liga_private.quota enable row level security;
alter table liga_private.daily enable row level security;
revoke all on all tables in schema liga_private from public, anon, authenticated;
grant select on liga_private.keys, liga_private.events, liga_private.daily to service_role;
grant insert on liga_private.events to service_role;
grant select,insert,update on liga_private.quota to service_role;

create function public.liga_receive(ticket_hash text, origin_hash text, payload jsonb)
returns int language plpgsql security invoker set search_path = '' as $$
declare n int;
begin
  if not exists(select 1 from liga_private.keys where purpose='ingest' and fingerprint=ticket_hash)
    then return 403; end if;
  if origin_hash is null or origin_hash !~ '^[a-f0-9]{64}$' then return 400; end if;
  insert into liga_private.quota as q values(origin_hash,date_trunc('minute',now()),1)
    on conflict(fingerprint,bucket) do update set hits=q.hits+1 where q.hits<60 returning hits into n;
  if n is null then return 429; end if;
  insert into liga_private.events values(payload->>'id',default,payload) on conflict(id) do nothing;
  return 200;
end $$;

create view liga_private.attempts with (security_invoker=true) as
select data->>'attempt' as attempt, data->>'version' as version, data->>'build' as build,
       min(received) as first_seen, max(received) as last_seen, count(*) as observations,
       max((data->>'mode')::int) as mode, bit_or((data->>'flags')::int) as flags,
       max((data->>'load')::int) as load, max((data->>'gap')::int) as gap,
       max((data->>'ping')::int) as ping, min(nullif((data->>'fps')::int,0)) as fps,
       max((data->>'pauses')::int) as pauses,
       min((data->>'tick')::bigint) filter(where (data->>'flags')::int & 280 <> 0) as tick,
       bit_or((data->>'difference')::int) as difference,
       bool_or(data->>'role'='1') and bool_or(data->>'role'='2') as paired
from liga_private.events group by 1,2,3;

create view liga_private.buckets with (security_invoker=true) as
select (first_seen at time zone 'UTC')::date as day, version, build, mode, jsonb_build_object(
  'n', count(*), 'reports',sum(observations),'paired',count(*) filter(where paired),
  'success',count(*) filter(where flags=0),'failed',count(*) filter(where flags&1<>0),
  'dropped',count(*) filter(where flags&2<>0),'timeout',count(*) filter(where flags&4<>0),
  'split',count(*) filter(where flags&8<>0),'isolated',count(*) filter(where flags&16<>0),
  'lag',count(*) filter(where flags&32<>0),'hang',count(*) filter(where flags&64<>0),
  'error',count(*) filter(where flags&128<>0),'replay',count(*) filter(where flags&256<>0),
  'pause',count(*) filter(where flags&512<>0),'pending',count(*) filter(where flags&1024<>0),
  'unclean',count(*) filter(where flags&2048<>0),'cancelled',count(*) filter(where flags&4096<>0),
  'maxLoad',max(load),'maxGap',max(gap),'maxPing',max(ping),'lowFps',min(fps)) as totals
from liga_private.attempts group by 1,2,3,4;
grant select on liga_private.attempts, liga_private.buckets to service_role;

-- Compare counters only within one generation and original tick. Delay is local to each peer.
create function liga_private.first_delta(a text,b text,v text) returns jsonb
language sql stable security invoker set search_path='' as $$
  with samples as (
    select data->>'generation' as gen, (s->>0)::bigint as tick, s
    from liga_private.events cross join lateral jsonb_array_elements(data->'trail') s
    where data->>'attempt'=a and data->>'build'=b and data->>'version'=v
  ), split as (
    select gen, tick from samples group by gen,tick having count(distinct s)>1 order by gen::bigint,tick limit 1
  )
  select jsonb_build_object('generation',gen::bigint,'tick',tick,'indices',jsonb_agg(idx order by idx))
  from (select gen,tick,idx from samples join split using(gen,tick)
        cross join generate_series(1,12) idx group by gen,tick,idx having count(distinct s->idx)>1) q
  group by gen,tick
$$;

create function public.liga_dashboard(admin_hash text)
returns jsonb language plpgsql stable security invoker set search_path='' as $$
begin
  if not exists(select 1 from liga_private.keys where purpose='admin' and fingerprint=admin_hash)
    then return null; end if;
  return jsonb_build_object(
   'generated',now(),
   'buckets',coalesce((select jsonb_agg(to_jsonb(d) order by d.day desc) from (
      select * from liga_private.buckets where day > (now() at time zone 'UTC')::date-30
      union all select * from liga_private.daily where day <= (now() at time zone 'UTC')::date-30
    ) d),'[]'::jsonb),
   'cases',coalesce((select jsonb_agg((to_jsonb(c)-'attempt') || jsonb_build_object(
       'ref',left(c.attempt,10),
       'delta',case when flags&24<>0 and observations>1 then liga_private.first_delta(attempt,build,version) end,
       'exception',(select jsonb_build_object('code',data->'code','module',data->'module','offset',data->'offset')
          from liga_private.events where data->>'attempt'=c.attempt and data->>'build'=c.build and data->>'code'<>'0' limit 1)
      ) order by last_seen desc)
    from (select * from liga_private.attempts where flags<>0 order by last_seen desc limit 100) c),'[]'::jsonb),
   'alerts',coalesce((select jsonb_agg(to_jsonb(t)) from (
      select build, version, bit, count(*) as n from liga_private.attempts cross join generate_series(0,11) bit
      where first_seen>=now()-interval '24 hours' and flags & (1<<bit)<>0
      group by build,version,bit having count(*)>=3 or bit in (3,11)
      order by count(*) desc limit 40) t),'[]'::jsonb));
end $$;

create function liga_private.maintain() returns void language plpgsql security invoker set search_path='' as $$
declare today date := (now() at time zone 'UTC')::date;
begin
  insert into liga_private.daily select * from liga_private.buckets
    on conflict(day,version,build,mode) do update set totals=excluded.totals;
  delete from liga_private.events e using liga_private.attempts a
    where (a.first_seen at time zone 'UTC')::date <= today-30 and e.data->>'attempt'=a.attempt
      and e.data->>'version'=a.version and e.data->>'build'=a.build;
  delete from liga_private.daily where day < today-89;
  delete from liga_private.quota where bucket<now()-interval '1 hour';
end $$;

revoke all on function public.liga_receive(text,text,jsonb), public.liga_dashboard(text),
  liga_private.first_delta(text,text,text), liga_private.maintain() from public,anon,authenticated;
grant execute on function public.liga_receive(text,text,jsonb), public.liga_dashboard(text),
  liga_private.first_delta(text,text,text) to service_role;

-- Embedded test PostgreSQL has no pg_cron. On Supabase the job must be installed.
do $$
begin
 if exists(select from pg_available_extensions where name='pg_cron') then
   create extension if not exists pg_cron;
   perform cron.schedule('liga-retention','17 * * * *','select liga_private.maintain()');
 end if;
end $$;
