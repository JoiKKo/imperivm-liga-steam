-- Same private read path. Names stay in expiring events, never in daily totals.
create or replace view liga_private.buckets with (security_invoker=true) as
select (first_seen at time zone 'UTC')::date as day, version, build, mode, jsonb_build_object(
  'n', count(*), 'reports',sum(observations),'paired',count(*) filter(where paired),
  'success',count(*) filter(where flags=0),'failed',count(*) filter(where flags&1<>0),
  'dropped',count(*) filter(where flags&2<>0),'timeout',count(*) filter(where flags&4<>0),
  'split',count(*) filter(where flags&8<>0),'isolated',count(*) filter(where flags&16<>0),
  'lag',count(*) filter(where flags&32<>0),'hang',count(*) filter(where flags&64<>0),
  'error',count(*) filter(where flags&128<>0),'replay',count(*) filter(where flags&256<>0),
  'pause',count(*) filter(where flags&512<>0),'pending',count(*) filter(where flags&1024<>0),
  'unclean',count(*) filter(where flags&2048<>0),'cancelled',count(*) filter(where flags&4096<>0),
  'network',count(*) filter(where flags&8192<>0),'quit',count(*) filter(where flags&16384<>0),
  'denied',count(*) filter(where flags&32768<>0),'windowClosed',count(*) filter(where flags&65536<>0),
  'peerLost',count(*) filter(where flags&131072<>0),'unknown',count(*) filter(where flags&2<>0 and flags&223232=0),
  'maxLoad',max(load),'maxGap',max(gap),'maxPing',max(ping),'lowFps',min(fps)) as totals
from liga_private.attempts group by 1,2,3,4;

create view liga_private.recent with (security_invoker=true) as
select data->>'attempt' as attempt, data->>'version' as version, data->>'build' as build,
       count(*) as observations, max((data->>'mode')::int) as mode, bit_or((data->>'flags')::int) as flags
from liga_private.events where received>=now()-interval '24 hours' group by 1,2,3;
revoke all on liga_private.recent from public, anon, authenticated;
grant select on liga_private.recent to service_role;

create or replace function public.liga_dashboard(admin_hash text)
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
   'last24h',coalesce((select jsonb_agg(to_jsonb(d)) from (
      select version,build,count(*) filter(where mode<=5) as attempts,sum(observations) as reports,
       count(*) filter(where flags&8<>0) as desyncs,
       count(*) filter(where flags&16<>0) as isolated,
       count(*) filter(where flags&256<>0) as replay,
       count(*) filter(where flags&8192<>0) as network,
       count(*) filter(where flags&16384<>0) as quit,
       count(*) filter(where flags&2048<>0) as unclean,
       count(*) filter(where flags&65536<>0) as window_closed,
       count(*) filter(where flags&131072<>0) as peer_lost,
       count(*) filter(where flags&32768<>0) as denied,
       count(*) filter(where flags&2<>0 and flags&223232=0) as unknown,
       count(*) filter(where flags&128<>0) as exceptions,
       count(*) filter(where flags&1<>0) as failed,
       count(*) filter(where flags&64<>0) as hangs
      from liga_private.recent
      group by version,build
   ) d),'[]'::jsonb),
   'cases',coalesce((select jsonb_agg((to_jsonb(c)-'attempt') || jsonb_build_object(
       'ref',left(encode(sha256(convert_to(c.attempt||'/'||c.version||'/'||c.build,'UTF8')),'hex'),24),
       'reports',(select jsonb_agg(jsonb_build_object(
            'role',e.data->'role','received',e.received,'flags',e.data->'flags',
            'seat',e.data->'seat','player',e.data->'player','started',e.data->'started',
            'refusal',e.data->'refusal','target',e.data->'target','state',e.data->'state',
            'retries',e.data->'retries','clock',e.data->'clock','code',e.data->'code',
            'tick',e.data->'tick','generation',e.data->'generation'
          ) order by e.received) from (
            select received,data from liga_private.events
            where data->>'attempt'=c.attempt and data->>'version'=c.version and data->>'build'=c.build
            order by received desc limit 32
          ) e),
       'delta',case when flags&24<>0 and observations>1 then liga_private.first_delta(attempt,build,version) end,
       'exception',(select jsonb_build_object('code',data->'code','module',data->'module','offset',data->'offset')
          from liga_private.events where data->>'attempt'=c.attempt and data->>'version'=c.version and data->>'build'=c.build and data->>'code'<>'0' limit 1)
      ) order by last_seen desc)
    from (select * from liga_private.attempts where flags<>0 and last_seen>=now()-interval '30 days' order by last_seen desc limit 100) c),'[]'::jsonb),
   'alerts',coalesce((select jsonb_agg(to_jsonb(t)) from (
      select build, version, bit, count(*) as n from liga_private.recent cross join generate_series(0,17) bit
      where bit not in (12,14,16) and flags & (1<<bit)<>0
      group by build,version,bit having count(*)>=3 or bit in (3,11)
      order by count(*) desc limit 40) t),'[]'::jsonb));
end $$;

revoke all on function public.liga_dashboard(text) from public, anon, authenticated;
grant execute on function public.liga_dashboard(text) to service_role;
