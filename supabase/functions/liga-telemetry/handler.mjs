// Runtime-neutral so the local harness exercises the production validator and auth path.
const hex = (s, n) => typeof s === 'string' && s.length === n && /^[0-9a-f]+$/.test(s)
const uint = (x, max = 4294967295) => Number.isInteger(x) && x >= 0 && x <= max
const bounds = {
  mode: 9, role: 3, flags: 8191, load: 600000, gap: 600000, ping: 60000,
  fps: 2000, pauses: 255, tick: undefined, generation: undefined,
  difference: 255, code: undefined, module: 2, offset: undefined
}

const detailBounds = {...bounds, flags:262143, seat:8, started:4102444800000, refusal:6, target:8, state:3, retries:255, clock:undefined}
const contextBounds = {...detailBounds, module:18, flags:524287}
const keys = (value,names) => value && typeof value==='object' && !Array.isArray(value) &&
  Object.keys(value).length===names.length && names.every(k=>Object.hasOwn(value,k))
const tuple = (a,size) => Array.isArray(a) && a.length===size && a.every(x=>uint(x))
const point = (module,offset) => module<=18 && ((module!==0 && module!==18) || offset===0)
function incident(f,hang,elapsed){
  if(!keys(f,['site','frames']) || !tuple(f.site,10) || !Array.isArray(f.frames) || f.frames.length>5) return false
  const [code,module,offset,op,area,thread,phase,ms,,resumed]=f.site
  if(hang!==(code===0) || !point(module,offset) || op>3 || area>3 || thread>2 || !phase || phase>33 || (phase>=12 && code!==0xe06d7363) ||
     (code!==0xc0000005 && (op || area)) || ms+resumed>elapsed) return false
  return f.frames.every(p=>tuple(p,2) && (p[0]===1 || p[0]===2))
}
function context(e){
  const d=e.diag
  if(!keys(d,['state','counts','faults','hang','steps','paths','stop','compared','playback']) ||
      !tuple(d.state,8) || d.state[4]>255 || !tuple(d.counts,3)) return false
  const elapsed=d.state[0], [faults,hangs]=d.counts
  if(!Array.isArray(d.faults) || d.faults.length!==Math.min(2,faults) ||
     !d.faults.every(f=>incident(f,false,elapsed)) ||
     (hangs?!(e.flags&64)||!incident(d.hang,true,elapsed):d.hang!==null)) return false
  if(faults){
    const [code,module,offset]=d.faults[0].site
    if(!(e.flags&128) || e.code!==code || e.module!==module || e.offset!==offset) return false
  }else if(e.code || e.module || e.offset || (e.flags&128)) return false
  if(!Array.isArray(d.steps) || d.steps.length>16 ||
     !d.steps.every((s,i)=>tuple(s,4) && s[0]>=1 && s[0]<=23 && s[1]<=elapsed && (!i||s[1]>=d.steps[i-1][1]))) return false
  if(!Array.isArray(d.paths) || d.paths.length>8 || (d.paths.length && !(e.flags&24)) ||
     !d.paths.every(p=>tuple(p,5) && p[0]<=e.tick)) return false
  const t=d.stop
  if(t!==null && (!tuple(t,10) || !t[0] || t[0]>10 || t.slice(3,7).some(x=>x>8) || t[7]>255))return false
  if(!!(e.flags&262144)!==!!(t&&t[0]>=5))return false
  if(!Array.isArray(d.compared) || d.compared.length>12)return false
  if(d.compared.length && (!t || t[0]>2 || !(e.flags&24) || t[1]!==e.tick || t[2]!==e.generation ||
     !d.compared.every((v,i)=>tuple(v,3)&&v[0]>=1&&v[0]<=12&&v[1]!==v[2]&&(!i||v[0]>d.compared[i-1][0]))))return false
  const p=d.playback
  if(p===null) return true
  if(!(e.flags&256) || ![6,7].includes(e.mode) || e.role!==3 || !keys(p,['state','values']) ||
     !tuple(p.state,5) || p.state[0]>=p.state[1] || p.state[3]>255 || !p.state[4] ||
     !Array.isArray(p.values) || !p.values.length || p.values.length>8) return false
  let mask=0
  for(const entry of p.values){
    if(!tuple(entry,3) || entry[0]>7 || entry[1]===entry[2] || (mask&(1<<entry[0]))) return false
    mask|=1<<entry[0]
  }
  return mask===e.difference
}
export function accepts(e) {
  if (!e || ![1,2,3].includes(e.schema) || !hex(e.id,32) || !hex(e.attempt,32) || !hex(e.build,12) ||
      typeof e.version !== 'string' || !/^[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}$/.test(e.version) ||
      Object.keys(e).length !== Object.keys(bounds).length + (e.schema === 3 ? 15 : e.schema === 2 ? 14 : 6)) return false
  for (const [k, max] of Object.entries(e.schema === 3 ? contextBounds : e.schema === 2 ? detailBounds : bounds)) {
    if (!Object.hasOwn(e,k) || !uint(e[k], max)) return false
  }
  if (e.schema === 3 && !context(e)) return false
  if (e.schema >= 2) {
    if (typeof e.player !== 'string' || new TextEncoder().encode(e.player).length>96 ||
        /[\u0000-\u001f\u007f-\u009f\u2028-\u202e\u2066-\u2069\ud800-\udfff]/u.test(e.player)) return false
    if ((e.player && !e.seat) || (e.seat && (![1,2].includes(e.role) || !e.started || e.mode<1 || e.mode>5))) return false
    if (e.started && e.started<946684800000) return false
    if ((e.flags&253952) && ![1,2].includes(e.role)) return false
    if (e.flags&32768) {
      if(!e.refusal || !e.retries) return false
      // A returning guest can report a single reply but cannot attest to the host's clock or seat state.
      if(e.role!==1 && !(e.role===2 && e.mode===2 && e.flags===32768 && e.retries===1 &&
          !e.started && !e.seat && !e.target && !e.state && !e.clock)) return false
    } else if(e.refusal || e.retries || e.target || e.state || e.clock) return false
  }
  if (!Array.isArray(e.trail) || e.trail.length > 64 || (e.trail.length && !(e.flags & 24))) return false
  if (e.module === 0 && e.offset !== 0) return false
  let last = -1
  for (const snapshot of e.trail) {
    if (!Array.isArray(snapshot) || snapshot.length !== 13 || !snapshot.every(n => uint(n)) ||
        snapshot[0] <= last || snapshot[0] > e.tick) return false
    last = snapshot[0]
  }
  return true
}

export async function digest(text) {
  const hash = new Uint8Array(await crypto.subtle.digest('SHA-256', new TextEncoder().encode(text)))
  return Array.from(hash,b => b.toString(16).padStart(2,'0')).join('')
}

async function parse(request) {
  if (request.headers.get('content-type')?.split(';')[0] !== 'application/json' ||
      Number(request.headers.get('content-length')) > 16384) return null
  const stream = request.body?.getReader()
  if (!stream) return null
  const buffer = new Uint8Array(16384)
  let length = 0
  for (;;) {
    const {value, done} = await stream.read()
    if (done) break
    if (length + value.byteLength > buffer.length) {
      await stream.cancel()
      return null
    }
    buffer.set(value, length)
    length += value.byteLength
  }
  return JSON.parse(new TextDecoder('utf-8',{fatal:true}).decode(buffer.subarray(0,length)))
}

export function makeHandler(rpc, salt) {
  if (!salt) throw Error('Missing backend credentials')
  return async request => {
    const headers = { 'Cache-Control':'no-store', 'Content-Type':'application/json',
      'Access-Control-Allow-Origin':'null', 'Access-Control-Allow-Methods':'POST, OPTIONS',
      'Access-Control-Allow-Headers':'authorization, content-type', 'X-Content-Type-Options':'nosniff' }
    const reply = (status, data = {}) => new Response(JSON.stringify(data), {status, headers})
    if (request.method === 'OPTIONS') return reply(200)
    if (request.method !== 'POST') return reply(405)
    try {
      const auth = request.headers.get('authorization') || ''
      const admin = /^Bearer ([0-9a-f]{64})$/.exec(auth)
      if (admin) {
        const result = await rpc('liga_dashboard', {admin_hash:await digest(admin[1])})
        return result ? reply(200,result) : reply(403)
      }
      const ticket = request.headers.get('x-liga-ticket')
      if (!hex(ticket,64)) return reply(403)
      const payload = await parse(request).catch(() => null)
      if (!accepts(payload)) return reply(400)
      const source = request.headers.get('cf-connecting-ip') || request.headers.get('x-forwarded-for')?.split(',').at(-1)?.trim() || 'unknown'
      const origin_hash = await digest([salt, Math.floor(Date.now()/3600000), source].join('|'))
      const status = await rpc('liga_receive', {ticket_hash:await digest(ticket), origin_hash, payload})
      return reply([200,400,403,429].includes(status) ? status : 503)
    } catch {
      return reply(503)
    }
  }
}
