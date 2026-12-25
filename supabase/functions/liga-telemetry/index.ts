import { makeHandler } from './handler.mjs'

const url = Deno.env.get('SUPABASE_URL')
const secret = JSON.parse(Deno.env.get('SUPABASE_SECRET_KEYS') || '{}').default ||
  Deno.env.get('SUPABASE_SERVICE_ROLE_KEY')
if (!url || !secret) throw Error('Configure server credentials')

async function rpc(name: string, args: Record<string, unknown>) {
  const headers = new Headers({'Content-Type':'application/json', apikey:secret})
  if (!secret.startsWith('sb_secret_')) headers.set('Authorization','Bearer ' + secret)
  const response = await fetch(url + '/rest/v1/rpc/' + name, {
    method:'POST', headers, body:JSON.stringify(args), redirect:'error', signal:AbortSignal.timeout(8000)
  })
  if (!response.ok) throw Error('Database unavailable')
  return response.json()
}
Deno.serve(makeHandler(rpc, secret))
