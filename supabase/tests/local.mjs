// Run from the repository root with Node 24. No network or hosted credentials.
import { createRequire } from 'node:module'
import { readFile, writeFile } from 'node:fs/promises'
import assert from 'node:assert/strict'
import { randomBytes } from 'node:crypto'
import { makeHandler, digest } from '../functions/liga-telemetry/handler.mjs'
const { PGlite } = createRequire(import.meta.url)('@electric-sql/pglite')
const db = new PGlite()
const handle = error => {
  console.error(error.message, error.detail || '', error.where || '', error.position || '')
  process.exitCode = 1
}
const query = async (q,args) => (await db.query(q,args)).rows
const token = () => randomBytes(32).toString('hex')
const ticket = token(), admin = token()
const event = (props = {}) => {
  const id = token().slice(0,32)
  return {schema:1,id,attempt:id,version:'1.3.2',build:'111aaa222bbb',mode:1,role:1,flags:0,
    load:4200,gap:0,ping:40,fps:60,pauses:0,tick:0,generation:0,difference:0,code:0,module:0,offset:0,trail:[],...props}
}
let requests = 0
async function rpc(name, args) {
  requests++
  if (name==='liga_receive') return (await query('select public.liga_receive($1,$2,$3) as result',
    [args.ticket_hash,args.origin_hash,JSON.stringify(args.payload)]))[0].result
  assert.equal(name,'liga_dashboard')
  return (await query('select public.liga_dashboard($1) as result',[args.admin_hash]))[0].result
}
let err
const handler = makeHandler(async (...args) => {
  try {return await rpc(...args)} catch(e) {err=e; throw e}
}, token())
async function send(body,expected = 200,headers={'x-liga-ticket':ticket}) {
  const result = await handler(new Request('https://mock.invalid/',{method:'POST',
    headers:{'content-type':'application/json',...headers},body:JSON.stringify(body)}))
  if (err) throw err
  assert.equal(result.status,expected)
  return await result.json()
}
const dashboard = () => send({},200,{authorization:'Bearer '+admin})
async function run(){
  await db.exec('create role anon; create role authenticated; create role service_role bypassrls;')
  const migration = await readFile(new URL('../migrations/20261225145310_liga_telemetry.sql',import.meta.url),'utf8')
  await db.exec(migration)
  await db.exec(await readFile(new URL('../migrations/20261225174536_liga_incidents.sql',import.meta.url),'utf8'))
  await db.exec(await readFile(new URL('../migrations/20261226072122_liga_diagnostic_context.sql',import.meta.url),'utf8'))
  await query("insert into liga_private.keys values('ingest',$1),('admin',$2)",[await digest(ticket),await digest(admin)])
  for (const role of ['anon','authenticated']) {
    await db.exec('set role '+role)
    for (const sql of ['select * from liga_private.events',"select public.liga_dashboard('x')",
      "select public.liga_receive('x','y','{}'::jsonb)"]) {
      await assert.rejects(db.exec(sql),e=>e.code==='42501')
    }
    await db.exec('reset role')
  }
  await db.exec('set role service_role')
  for (const invalid of [{name:'private'},{ip:'127.0.0.1'},{chat:'text'},{id:'invalid'},{load:-1},
      {flags:8192},{version:'1 2'},{trail:[[1]]},{trail:Array(65).fill(Array(13).fill(0)),flags:8},
      {tick:5,flags:8,trail:[Array(13).fill(6)]},{build:'a'.repeat(17000)}]) await send(event(invalid),400)
  assert.equal(requests,0)
  await send({},403,{})
  await send({},403,{authorization:'Bearer '+ticket})
  await send(event(),403,{'x-liga-ticket':admin})
  assert.equal((await dashboard()).buckets.length,0)
  const detailed = props=>event({schema:2,mode:2,started:1798220734560,seat:1,player:'',refusal:0,target:0,state:0,retries:0,clock:0,...props})
  for(const bad of [{player:'a'.repeat(97)},{player:'line\nbreak'},{player:'\u202e'},{player:'abc',seat:0},
    {flags:262144},{seat:9},{steamid:'x'},{refusal:2},{flags:32768,retries:1,refusal:8},{role:2,flags:32768,refusal:1,retries:1}])
    await send(detailed(bad),400)
  const rejected=detailed({player:'Test Host',flags:32768,refusal:2,target:2,state:2,retries:11,clock:96000})
  const interrupted=detailed({role:2,seat:2,player:'Prueba Ñ <b>test</b>',attempt:rejected.attempt,flags:2048|128,code:3221225477})
  await db.exec('begin')
  for(const flags of [8192,16384,65536,131072,2,128]) await send(detailed({flags}))
  const receipt=()=>detailed({attempt:rejected.attempt,role:2,started:0,seat:0,flags:32768,refusal:2,retries:1})
  for (const bad of [{target:2},{state:2},{clock:1},{retries:2},{flags:32768|8},{mode:1}])await send({...receipt(),...bad},400)
  await send(rejected)
  for(let i=0;i<11;++i)await send(receipt())
  await send(interrupted)
  await send(interrupted)
  const checked=await dashboard()
  const item=checked.cases.find(c=>c.flags&32768)
  assert.equal(item.ref.length,24)
  assert.equal(item.paired,true)
  assert.equal(item.observations,13)
  assert.equal(item.reports.filter(r=>r.role===2&&r.refusal).length,11)
  assert.equal(item.reports.find(r=>r.role===1).retries,11)
  assert.equal(item.reports.find(r=>r.role===2&&r.seat).player,interrupted.player)
  assert.equal(checked.last24h[0].attempts,7)
  const totals=checked.buckets[0].totals
  for(const k of ['network','quit','windowClosed','peerLost','unknown','unclean','denied']) assert.equal(totals[k],1)
  assert.equal(totals.error,2)
  assert.equal(totals.split,0)
  assert.ok(!JSON.stringify(checked.buckets).includes('Test Host'))
  assert.ok(!JSON.stringify(checked.last24h).includes('Test Host'))
  await db.exec('rollback')
  console.log('PASS v2 network, voluntary quit, window close, unclean restart, peer loss, unknown, 11 ranked denials, scoped names and daily counts')
  const fault={site:[0xc0000005,2,4547,2,2,1,3,2000,129,350],frames:[[1,512],[2,3760]]}
  const diag={state:[4000,149,2,456,3,120,1400,10],counts:[1,1,0],faults:[fault],
    hang:{site:[0,3,489,0,0,1,3,2400,149,0],frames:[[2,8012]]},
    steps:[[2,0,0,2],[16,2000,129,0xc0000005],[18,2350,140,0],[17,2400,149,0]],paths:[],stop:null,compared:[],playback:null}
  const incident=detailed({schema:3,flags:128|64,code:0xc0000005,module:2,offset:4547,diag})
  const viewing=detailed({schema:3,mode:6,role:3,seat:0,started:0,tick:774401,difference:3,flags:256,
    diag:{...diag,counts:[0,0,0],faults:[],hang:null,steps:[],playback:{state:[391,400,773501,33,2],values:[[0,45,11],[1,56,22]]}}})
  for(const bad of [{...diag,username:'raw'},{...diag,steps:[[9,8,7,'unsafe']]},{...diag,paths:[[0,1,2,3,4]]},
    {...diag,state:[1,2]},{...diag,counts:[3,1,0]},{...diag,faults:[{...fault,frames:[[4,444]]}]},
    {...diag,steps:Array(17).fill([1,0,0,0])},{...diag,hang:{...diag.hang,ip:'x'}},
    {...diag,faults:[{...fault,site:[0xc0000005,2,4547,9,2,1,3,1000,129,350]}]}])await send({...incident,diag:bad},400)
  await send({...viewing,difference:1},400)
  await send({...viewing,mode:1},400)
  await send({...viewing,diag:{...viewing.diag,playback:{state:[0,1,2,3,4],values:[[0,5,6],[0,2,3]]}}},400)
  await db.exec('begin')
  await send(incident)
  await send({...incident,id:token().slice(0,32),role:2,seat:2})
  await send({...incident,id:token().slice(0,32),attempt:token().slice(0,32)})
  await send(viewing)
  await send({...viewing,id:token().slice(0,32),attempt:token().slice(0,32),mode:7})
  const proof=detailed({schema:3,flags:8,role:1,tick:8069,generation:2,diag:{...viewing.diag,playback:null,
    stop:[1,8069,2,1,1,1,2,3,7,8068],compared:[[1,342,455],[3,567,991]],paths:[[8069,40,0,1,4]]}})
  await send({...proof,generation:1},400)
  await send({...proof,flags:0},400)
  await send(proof)
  await send({...proof,id:token().slice(0,32),attempt:token().slice(0,32),flags:262144,
    diag:{...proof.diag,stop:[7,8069,2,1,1,1,2,3,7,8068],compared:[],paths:[]}})
  const v3=await dashboard()
  assert.equal(v3.last24h[0].stopped,1)
  assert.equal(v3.cases.find(c=>c.flags===8).delta,null)
  assert.deepEqual(v3.cases.find(c=>c.flags===8).reports[0].diag.compared,proof.diag.compared)
  assert.equal(v3.last24h[0].live,1)
  assert.equal(v3.last24h[0].recording,1)
  assert.equal(v3.patterns.length,2)
  assert.ok(v3.patterns.every(p=>p.reports===3&&p.cases===2))
  assert.deepEqual(v3.cases.find(c=>c.flags===192).reports[0].diag,diag)
  assert.equal(v3.cases.find(c=>c.mode===6).reports[0].diag.playback.values[1][1],56)
  await db.exec('rollback')
  console.log('PASS v3 fault and hang grouping, recovery, live vs recording, 14 invalid payloads')
  if (process.argv[3]) {
    const native=JSON.parse(await readFile(process.argv[3],'utf8'))
    assert.equal(native.schema,3)
    assert.deepEqual(native.diag.compared,[[1,0xff012345,1234],[3,0,333]])
    assert.equal(native.trail.length,64)
    assert.equal(native.tick,8069)
    assert.equal(native.player,"Demo Guest")
    assert.equal(native.seat,2)
    await db.exec('begin')
    await send(native)
    await send(native)
    const result=await dashboard()
    assert.equal(result.cases.length,1)
    assert.equal(result.cases[0].observations,1)
    assert.equal(result.cases[0].tick,8069)
    assert.deepEqual(result.cases[0].reports[0].diag,native.diag)
    assert.equal(result.cases[0].reports[0].player,native.player)
    assert.equal(result.cases[0].reports[0].started,native.started)
    assert.equal(result.buckets[0].totals.split,1)
    await db.exec('rollback')
    console.log('PASS Windows C++ payload with 64 snapshots > receiver > SQL > private dashboard')
  }
  const host=event({flags:1|64|512,load:10110,pauses:3})
  await send(host)
  await send(host)
  await send(event({attempt:host.attempt,role:2,flags:1,gap:9100,mode:0}))
  let d=await dashboard()
  assert.equal(d.cases.length,1)
  assert.equal(d.cases[0].observations,2)
  assert.equal(d.buckets[0].totals.failed,1)
  assert.equal(d.buckets[0].totals.split,0)
  assert.equal(d.buckets[0].totals.paired,1)
  const snap=(tick,n)=>[tick,n,n+1,0,0,0,2,3,4,120,255,1400,1344850]
  const split=event({flags:8,tick:8069,trail:[snap(8068,0),snap(8069,2)]})
  await send(split)
  await send(event({...split,id:token().slice(0,32),generation:1,trail:[snap(8068,9)]}))
  assert.equal((await dashboard()).cases[0].delta,null)
  await send(event({...split,id:token().slice(0,32),role:2,trail:[snap(8068,0),snap(8069,3)]}))
  d=await dashboard()
  assert.deepEqual(d.cases[0].delta,{generation:0,tick:8069,indices:[1,2]})
  assert.equal(d.alerts[0].bit,3)
  assert.equal(d.cases[0].reports.filter(r=>r.sync).length,2)
  assert.ok(d.cases[0].reports.filter(r=>r.sync).every(r=>r.sync[0]===8069&&r.generation===0))
  assert.ok(!JSON.stringify(d).includes(split.attempt))
  await send(event({flags:4}))
  await send(event({flags:256,mode:6,tick:71201,difference:67,role:3}))
  await send(event({flags:1024,mode:9,role:0}))
  await send(event({flags:128,mode:2,code:3221225477,module:1,offset:444}))
  await send(event({flags:1}))
  await send(event({flags:1}))
  assert.ok((await dashboard()).alerts.some(a=>a.bit===0 && a.n===3))
  const quota=await query('select hits from liga_private.quota')
  assert.equal(quota.length,1)
  await query('update liga_private.quota set hits=60')
  await send(event(),429)
  await db.exec('reset role')
  assert.equal((await query('select count(*) as n from liga_private.events'))[0].n,11)
  const old=event({version:'1.2.0'})
  await query("insert into liga_private.events values ($1,now()-interval '31 days',$2)",[old.id,JSON.stringify(old)])
  await db.exec("insert into liga_private.daily values(current_date-92,'1.0','unused',0,'{}'); select liga_private.maintain()")
  assert.equal((await query("select count(*) as n from liga_private.events where data->>'version'='1.2.0'"))[0].n,0)
  assert.equal((await query("select count(*) as n from liga_private.daily where version='1.2.0'"))[0].n,1)
  assert.equal((await query("select count(*) as n from liga_private.daily where version='1.0'"))[0].n,0)
  const records = []
  for (let day=0;day<30;day++) for(let i=0;i<18+(day*11)%24;i++) {
    const flags=i===2 && day%3===0 ? 4 : i===6 && day%5===0 ? 64 : i===10 && day%2===1 ? 2 : 0
    const e=event({mode:i%3===0?2:1,flags,load:3000+i*50,gap:flags?8000:0,
      ...(day>=15?{version:'1.3.1',build:'1234abcd1234'}:{})})
    records.push({day,e})
  }
  await query("insert into liga_private.events select item->'e'->>'id', now()-((item->>'day')::int*interval '1 day'),item->'e' from jsonb_array_elements($1::jsonb) item",[JSON.stringify(records)])
  await db.exec('set role service_role')
  await query("insert into liga_private.events values ($1,now(),$2),($3,now(),$4)",[rejected.id,JSON.stringify(rejected),interrupted.id,JSON.stringify(interrupted)])
  for(let i=0;i<11;++i){
    const r=receipt()
    await query("insert into liga_private.events values ($1,now(),$2)",[r.id,JSON.stringify(r)])
  }
  await query('update liga_private.quota set hits=0')
  await send(detailed({flags:32,tick:12082,role:2,generation:1}))
  const replay=detailed({flags:256,tick:280,difference:3,role:3,mode:7,started:0,seat:0})
  for(let i=0;i<3;i++)await send({...replay,id:token().slice(0,32)})
  d=await dashboard()
  const retry=d.cases.find(c=>c.mode===7 && c.tick===280)
  assert.equal(retry.observations,3)
  assert.equal(retry.difference,3)
  assert.equal(d.cases.find(c=>c.flags===32).reports[0].tick,12082)
  await send(incident)
  await send(viewing)
  d=await dashboard()
  if(process.argv[2]) await writeFile(process.argv[2],JSON.stringify(d))
  console.log('PASS PostgreSQL + handler / RLS, roles, private dashboard, 11 invalid bodies, retries, quotas, purge, 8069, replay, startup, alerts. Synthetic events:',records.length+30)
}
try { await run() } catch(e) {handle(e)} finally {await db.close()}
