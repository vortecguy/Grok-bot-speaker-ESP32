// The firmware update page (src/Firmware.cpp). The device sends FIRMWARE_PAGE_A, a JSON object with its board,
// version, the project site's firmware folder and the text every Grok Bot Speaker firmware carries, then
// FIRMWARE_PAGE_B.
#pragma once

#include <pgmspace.h>

static const char FIRMWARE_PAGE_A[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Grok Bot update</title>
<style>*{box-sizing:border-box}body{margin:0;background:#0f1316;color:#e8edf0;font:15px/1.45 system-ui,sans-serif}
main{max-width:560px;margin:0 auto;padding:20px 16px;display:grid;grid-template-columns:minmax(0,1fr);gap:14px}
input,button{font:inherit}button{font-weight:600;border:0;border-radius:8px;padding:12px;background:#f08a24;color:#fff}
p{color:#94a2ab;margin:0}b{color:#e8edf0}a{color:#f08a24}code{color:#e8edf0;font-size:14px;word-break:break-all}
.box{border:1px solid #26323a;border-radius:10px;padding:12px 14px;display:grid;gap:8px}
ul{margin:0;padding:0;list-style:none;display:grid;gap:8px;color:#94a2ab}li{display:grid;grid-template-columns:22px 1fr}
li i{font-style:normal;font-weight:700}button:disabled{opacity:.5}li.yes i{color:#38c172}li.no i{color:#ff8a65}li.yes code{color:#38c172}
#msg.bad{color:#ff8a65}</style></head><body><main>
<h1>Update firmware</h1><script>const B=)HTML";

static const char FIRMWARE_PAGE_B[] PROGMEM = R"HTML(</script>
<p id="dev"></p>
<div class="box">
<p><b>The file for this speaker:</b> <code>grokbot-speaker-&lt;version&gt;-update.bin</code></p>
<p>A release has several files. Pick the one with the check mark:</p>
<ul id="files"></ul>
<p id="latest">Checking for the latest version…</p>
<button id="auto" type="button" hidden></button>
<p><a href="https://github.com/vortecguy/Grok-bot-speaker-ESP32/releases/latest" target="_blank" rel="noopener">Grok Bot Speaker releases on GitHub</a></p>
</div>
<form id="f"><input id="file" type="file" accept=".bin" required> <button>Upload</button></form>
<p id="msg" role="status"></p>
<p>The speaker stops talking and playing while it updates. Keep it powered until it restarts (about a minute in
all). Settings, WiFi and what Grok remembers are kept.</p>
<p><a href="/">Back to the menu</a></p>
</main><script>
const $=id=>document.getElementById(id)
$("dev").innerHTML="This speaker: <b></b> running Grok Bot <b></b>"
$("dev").children[0].textContent=B.board;$("dev").children[1].textContent="v"+B.version
// Every file in a release: [use it here?, name, what it is]
const FILES=[
  [1,"grokbot-speaker-<version>-update.bin","Use this one: updates this speaker over WiFi, on this page."],
  [0,"grokbot-speaker-<version>.bin","The complete image for a new board, flashed once over USB at address 0x0. It won't install here."],
  [0,"…-licenses.zip and SHA256SUMS.txt","License texts and checksums, not firmware."]]
for(const [ok,name,what] of FILES){
  const li=document.createElement("li");li.className=ok?"yes":"no"
  li.innerHTML="<i></i><span><code></code><br></span>"
  li.querySelector("i").textContent=ok?"✓":"✗";li.querySelector("code").textContent=name
  li.querySelector("span").append(what);$("files").append(li)}
// Versions such as 0.2.0-beta5 compare as [0,2,0,5]; a final 0.2.0 comes after all of its betas.
function ver(v){const m=/^(\d+)\.(\d+)\.(\d+)(?:-\D*(\d+))?/.exec(v)||[];return [+m[1]||0,+m[2]||0,+m[3]||0,m[4]===undefined?1e9:+m[4]]}
function cmp(a,b){a=ver(a);b=ver(b);for(let i=0;i<4;i++)if(a[i]!=b[i])return a[i]-b[i];return 0}
// The newest release, as published on the project site with the update file beside it (GitHub's own downloads
// can't be fetched by a web page; GitHub Pages allows it). The query keeps caches out.
let NEW=null
fetch(B.feed+"latest.json?t="+Date.now(),{cache:"no-store"}).then(r=>r.json()).then(j=>{
  const tag=String(j.version||""),f=j.esp32s3,l=$("latest")
  if(!tag||!f||!f.file)throw 0
  const d=cmp(tag,B.version)
  if(d==0){l.textContent="This speaker has the latest version, v"+tag+"."}
  else if(d<0){l.textContent="This speaker runs v"+B.version+", newer than the latest release (v"+tag+"). No update needed."}
  else{
    NEW={tag,...f}
    l.textContent="A newer version is out: v"+tag+". Install it with the button, or download it yourself: "
    const k=document.createElement("a");k.href="https://github.com/vortecguy/Grok-bot-speaker-ESP32/releases/download/v"+tag+"/"+f.file;k.textContent=f.file;l.append(k)
    $("auto").textContent="Download and install v"+tag;$("auto").hidden=false}
}).catch(()=>{$("latest").textContent="Couldn't check for a newer version: this browser may have no internet connection. Download the file from GitHub."})
// What a file is, from its first bytes (an ESP32-S3 app image: 0xE9, chip id 9, the app descriptor's magic at
// byte 32; the complete USB image starts with the bootloader, also 0xE9 but without that magic), and whether it
// carries the text every Grok Bot Speaker firmware has. The device checks the same.
function has(d,s){const t=new TextEncoder().encode(s);outer:for(let i=d.indexOf(t[0]);i>=0&&i<=d.length-t.length;i=d.indexOf(t[0],i+1)){for(let j=1;j<t.length;j++)if(d[i+j]!=t[j])continue outer;return true}return false}
function problem(d){
  if(d.length<36||d[0]!=0xe9)return"This isn't a firmware file. Download grokbot-speaker-<version>-update.bin from GitHub."
  const app=d[32]==0x32&&d[33]==0x54&&d[34]==0xcd&&d[35]==0xab,chip=d[12]|d[13]<<8
  if(!app&&chip==9)return"This is the complete image for the first install over USB. For an update here, use grokbot-speaker-<version>-update.bin."
  if(!app)return"This isn't a firmware file. Download grokbot-speaker-<version>-update.bin from GitHub."
  if(chip!=9)return"This firmware is for a different chip, not this speaker's ESP32-S3."
  if(!has(d,B.id))return"This is firmware for something else, not a Grok Bot Speaker."
  return""}
// SHA-256 of the downloaded file, checked against the published one: the page is served over plain http, where
// the browser's own crypto is not available.
function sha256(d){
  const K=[],H=[1779033703,3144134277,1013904242,2773480762,1359893119,2600822924,528734635,1541459225]
  for(let n=2,c=0;c<64;n++){let p=1;for(let i=2;i*i<=n;i++)if(n%i==0){p=0;break}if(p)K[c++]=(Math.cbrt(n)%1)*4294967296|0}
  const l=d.length,nb=((l+9+63)>>6)<<6,m=new Uint8Array(nb);m.set(d);m[l]=128
  const v=new DataView(m.buffer);v.setUint32(nb-8,Math.floor(l/536870912));v.setUint32(nb-4,l*8>>>0)
  const w=new Int32Array(64),R=(x,n)=>x>>>n|x<<32-n
  for(let o=0;o<nb;o+=64){
    for(let i=0;i<16;i++)w[i]=v.getInt32(o+i*4)
    for(let i=16;i<64;i++){const a=w[i-15],b=w[i-2];w[i]=(R(a,7)^R(a,18)^a>>>3)+w[i-16]+(R(b,17)^R(b,19)^b>>>10)+w[i-7]|0}
    let [a,b,c,e,f,g,h,k]=H,t
    for(let i=0;i<64;i++){t=k+(R(f,6)^R(f,11)^R(f,25))+(f&g^~f&h)+K[i]+w[i]|0
      const u=(R(a,2)^R(a,13)^R(a,22))+(a&b^a&c^b&c)|0;k=h;h=g;g=f;f=e+t|0;e=c;c=b;b=a;a=t+u|0}
    ;[a,b,c,e,f,g,h,k].forEach((x,i)=>H[i]=H[i]+x|0)}
  return H.map(x=>(x>>>0).toString(16).padStart(8,"0")).join("")}
function say(t,bad){const m=$("msg");m.className=bad?"bad":"";m.textContent=t}
function busy(on){$("auto").disabled=on;$("f").querySelector("button").disabled=on}
// After the upload the speaker restarts: wait until it answers again, then reload to show the new version.
function back(){let n=0;const t=setInterval(()=>{if(++n>40){clearInterval(t);say("The speaker hasn't come back yet. Reload this page in a minute.",1);return}
  fetch("/firmware",{cache:"no-store"}).then(r=>{if(r.ok&&n>3){clearInterval(t);location.reload()}}).catch(()=>{})},3000)}
async function upload(blob,name){
  const p=problem(new Uint8Array(await blob.arrayBuffer()))
  if(p){say(p,1);busy(false);return}
  const fd=new FormData();fd.append("firmware",blob,name||"firmware.bin")
  const x=new XMLHttpRequest();x.open("POST","/firmware")
  x.upload.onprogress=p=>say("Installing: uploading to the speaker "+Math.round(p.loaded*100/p.total)+"%")
  x.onload=()=>{if(x.status==200){say("Installed. The speaker is restarting; this page reloads when it's back.");back()}else{say("Update failed: "+x.responseText+" Nothing was changed.",1);busy(false)}}
  x.onerror=()=>{say("Upload interrupted. Nothing was changed.",1);busy(false)};x.send(fd)}
$("f").addEventListener("submit",e=>{e.preventDefault();busy(true);say("");const f=$("file").files[0];upload(f,f.name)})
$("auto").addEventListener("click",async()=>{
  if(!NEW)return;busy(true)
  try{
    const r=await fetch(B.feed+NEW.file,{cache:"no-store"});if(!r.ok)throw"the download failed ("+r.status+")"
    const rd=r.body.getReader(),parts=[];let got=0
    for(;;){const {done,value}=await rd.read();if(done)break;parts.push(value);got+=value.length
      say("Downloading v"+NEW.tag+": "+Math.round(got*100/NEW.size)+"%")}
    const d=new Uint8Array(got);let o=0;for(const p of parts){d.set(p,o);o+=p.length}
    if(got!=NEW.size)throw"the download was incomplete"
    say("Checking the download…");await new Promise(r=>setTimeout(r,20))
    if(sha256(d)!=NEW.sha256)throw"the download didn't match its checksum"
    upload(new Blob([d]),NEW.file)
  }catch(e){say("Couldn't download the update: "+(typeof e=="string"?e:"no internet connection?")+". Nothing was changed; try again, or download the file yourself.",1);busy(false)}})
</script></body></html>)HTML";
