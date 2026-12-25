// Headless integration test. Route all requests to the synthetic backend, including the hosted-mode login.
import assert from 'node:assert/strict'
import { createRequire } from 'node:module'
import { readFile,writeFile } from 'node:fs/promises'
import path from 'node:path'
import { pathToFileURL } from 'node:url'
const { chromium }=createRequire(import.meta.url)('playwright-core')
const html=await readFile(new URL('../panel/index.html',import.meta.url),'utf8')
const fixture=await readFile(process.argv[2],'utf8')
const output=path.resolve(process.argv[3])
const local=html.replace('null /* fixture */',()=>fixture.replaceAll('<','\\u003c'))
await writeFile(output,local)
const browser=await chromium.launch({executablePath:process.env.CHROME_BIN || 'C:/Program Files/Google/Chrome/Application/chrome.exe',headless:true})
try {
 const page=await browser.newPage({viewport:{width:1366,height:970},offline:true})
 const errors=[]
 page.on('pageerror',err=>errors.push(err.message))
 let calls=0
 await page.route(/https?:.*/,async route=>{
  calls++
  const admin=route.request().headers().authorization==='Bearer '+'a'.repeat(64)
  return route.fulfill({status:admin?200:403,headers:{'access-control-allow-origin':'null','content-type':'application/json'},body:admin?fixture:'{}'})
 })
 await page.goto(pathToFileURL(output).href)
 assert.ok(await page.locator('#board').isVisible())
 assert.equal(await page.locator('.bar').count(),14)
 assert.equal(await page.locator('.metric').count(),4)
 if(process.argv[4])await page.screenshot({path:process.argv[4]})
 await page.selectOption('#category','3')
 await page.locator('#cases button').first().click()
 const text=await page.locator('#detail').textContent()
 assert.match(text,/8069/)
 assert.match(text,/Hilos/)
 await page.locator('#close').click()
 await page.selectOption('#category','')
 await page.selectOption('#days','30')
 assert.equal(await page.locator('#compare tr').count(),2)
 await page.selectOption('#build','1234abcd1234')
 assert.equal(await page.locator('.bar').count(),30)
 for (const width of [390,720,1280]){
  await page.setViewportSize({width,height:900})
  assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth>innerWidth),false)
 }
 assert.equal(calls,0)
 await page.goto('about:blank')
 await page.setContent(html.replace("const project = ''","const project = 'xxxxxxxxxxxxxxxxxxxx'"))
 assert.equal(await page.locator('#board').isVisible(),false)
 await page.fill('#key','b'.repeat(64))
 await page.click('#auth button')
 await page.waitForFunction(()=>document.querySelector('#status').textContent.length>0)
 assert.equal(await page.locator('#board').isVisible(),false)
 await page.fill('#key','a'.repeat(64))
 await page.click('#auth button')
 await page.waitForSelector('#board',{timeout:4000})
 await page.click('#exit')
 assert.equal(await page.locator('#board').isVisible(),false)
 assert.equal(await page.locator('#cases tr').count(),0)
 assert.deepEqual(errors,[])
 console.log('PASS local demo offline, filter, two versions, tick 8069, three widths, denied access, synthetic admin login, logout')
}finally{await browser.close()}
