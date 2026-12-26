-- Private diagnostic context and grouped faults. No change to ingestion rights or retention.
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
       count(*) filter(where flags&256<>0 and mode=6) as live,
       count(*) filter(where flags&256<>0 and mode=7) as recording,
       count(*) filter(where flags&262144<>0) as stopped,
       count(*) filter(where flags&32<>0) as lagged, count(*) filter(where flags&4<>0) as timeout,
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
   'patterns',coalesce((select jsonb_agg(to_jsonb(p)) from (
      select data->>'version' as version, data->>'build' as build, site->0 as code, site->1 as module,
             site->2 as offset, site->3 as access_kind, site->6 as phase,
             count(distinct data->>'attempt') as cases, count(*) as reports, max(received) as latest
      from liga_private.events cross join lateral (values
         (coalesce(data#>'{diag,faults,0,site}',case when data->>'code'<>'0' then
           jsonb_build_array(data->'code',data->'module',data->'offset',0,0,0,(data->>'mode')::int+1) end)),
         (data#>'{diag,hang,site}')) as evidence(site)
      where received>=now()-interval '24 hours' and jsonb_typeof(site)='array'
      group by 1,2,3,4,5,6,7 order by count(distinct data->>'attempt') desc, max(received) desc limit 24
    ) p),'[]'::jsonb),
   'cases',coalesce((select jsonb_agg((to_jsonb(c)-'attempt') || jsonb_build_object(
       'ref',left(encode(sha256(convert_to(c.attempt||'/'||c.version||'/'||c.build,'UTF8')),'hex'),24),
       'reports',(select jsonb_agg(jsonb_build_object(
            'role',e.data->'role','received',e.received,'flags',e.data->'flags',
            'seat',e.data->'seat','player',e.data->'player','started',e.data->'started',
            'refusal',e.data->'refusal','target',e.data->'target','state',e.data->'state',
            'retries',e.data->'retries','clock',e.data->'clock','code',e.data->'code',
            'tick',e.data->'tick','generation',e.data->'generation',
            'schema',e.data->'schema','diag',e.data->'diag','difference',e.data->'difference',
            'module',e.data->'module','offset',e.data->'offset','load',e.data->'load',
            'ping',e.data->'ping','gap',e.data->'gap','fps',e.data->'fps','pauses',e.data->'pauses',
            'sync',case when c.delta is not null and e.data->'generation'=c.delta->'generation'
              then (select sample from jsonb_array_elements(e.data->'trail') sample where sample->0=c.delta->'tick' limit 1) end
          ) order by e.received) from (
            select received,data from liga_private.events
            where data->>'attempt'=c.attempt and data->>'version'=c.version and data->>'build'=c.build
            order by received desc limit 32
          ) e),
       'exception',(select jsonb_build_object('code',data->'code','module',data->'module','offset',data->'offset')
          from liga_private.events where data->>'attempt'=c.attempt and data->>'version'=c.version and data->>'build'=c.build and data->>'code'<>'0' order by received limit 1)
      ) order by last_seen desc)
    from (select a.*,case when flags&24<>0 and observations>1 then liga_private.first_delta(attempt,build,version) end as delta
          from (select * from liga_private.attempts where flags<>0 and last_seen>=now()-interval '30 days'
                order by last_seen desc limit 100) a offset 0) c),'[]'::jsonb),
   'alerts',coalesce((select jsonb_agg(to_jsonb(t)) from (
      select build, version, bit, count(*) as n from liga_private.recent cross join generate_series(0,18) bit
      where bit not in (12,14,16) and flags & (1<<bit)<>0
      group by build,version,bit having count(*)>=3 or bit in (3,11)
      order by count(*) desc limit 40) t),'[]'::jsonb));
end $$;

revoke all on function public.liga_dashboard(text) from public, anon, authenticated;
grant execute on function public.liga_dashboard(text) to service_role;
