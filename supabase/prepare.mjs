// Offline only. Run after the operator chooses a dedicated project.
// Creates a fresh, private output directory. Never overwrite an existing deployment.
import { randomBytes, createHash } from 'node:crypto'
import { mkdir, readFile, writeFile } from 'node:fs/promises'
import path from 'node:path'
import os from 'node:os'
const ref = process.argv[2]
if (!/^[a-z0-9]{20}$/.test(ref || '')) throw Error('Expected the 20-character Supabase project ref')
const dir = path.join(process.env.LOCALAPPDATA || os.homedir(), 'ImperivmWarclans',ref)
await mkdir(path.dirname(dir), {recursive:true, mode:0o700})
await mkdir(dir,{mode:0o700})
const key = () => randomBytes(32).toString('hex')
const digest = value => createHash('sha256').update(value).digest('hex')
const save = (name, value) => writeFile(path.join(dir,name),value,{mode:0o600,flag:'wx'})
const ingest=key()
const admin=key()
const page=await readFile(new URL('./panel/index.html',import.meta.url),'utf8')
await save('panel.html',page.replace("const project = ''", "const project = '"+ref+"'"))
await save('lectura-privada.txt', admin+'\n')
await save('cmake-publico.txt','-DLIGA_PROJECT_REF='+ref+' -DLIGA_PUBLIC_TICKET='+ingest+'\n')
await save('activar.sql',"insert into liga_private.keys(purpose,fingerprint) values\n"+
  " ('ingest','"+digest(ingest)+"'),\n ('admin','"+digest(admin)+"');\n")
console.log('Kit local creado en '+dir+'. Guarda la clave de lectura en un gestor privado. No se ha conectado a Supabase.')
