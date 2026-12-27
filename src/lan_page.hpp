#pragma once
// The document is public on the private subnet. No secret or filename is
// embedded in this response. Authenticated results only enter textContent.
namespace lan {
constexpr char pageHtml[] = R"html(<!doctype html>
<html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>海湾 · 局域网传输</title><link rel="icon" href="data:,">
<style nonce="@NONCE@">
*{box-sizing:border-box}body{margin:0;background:#101d29;color:#f6fbff;font:16px/1.65 system-ui,sans-serif}main{max-width:760px;margin:7vh auto;padding:0 22px}small{color:#67edd5;letter-spacing:.22em;font-weight:700}h1{margin:.3em 0;font-size:clamp(28px,5vw,38px)}h2{font-size:19px;margin:0}p{color:#b2c8d9;margin:8px 0}section{padding:21px;background:#1b2c3c;border-radius:16px;margin:20px 0}div,li{display:flex;gap:12px;align-items:center;flex-wrap:wrap}div{justify-content:space-between}ul{padding:0;margin:0}li{border-top:1px solid #344957;padding-top:13px;margin-top:13px}span{flex:1;overflow-wrap:anywhere}button,input{font:inherit;padding:.65em .95em;border-radius:10px;border:1px solid transparent;background:#66efcf;color:#102131;font-weight:700;cursor:pointer}input{flex:1;min-width:0;max-width:100%;background:#10202f;color:#fff;font-weight:400;border-color:#567189;cursor:text}input[type=file]{font-size:14px;cursor:pointer}button:disabled{opacity:.5;cursor:wait}em{font:14px system-ui;color:#bed2e1}#msg{color:#82ffe1}#code{letter-spacing:.1em}label{display:block;margin-bottom:10px}button:focus-visible,input:focus-visible{outline:3px solid #ffcf82}
</style>
<main><small>HARBOR / TRANSFER</small><h1>局域网传输</h1>
<p>与 Switch 共享 SD 卡的 /Transfer 文件夹。仅在可信网络使用，HTTP 传输没有加密。</p>
<section id="gate"><label for="code">输入主机显示的临时码</label><div>
<input id="code" autocomplete="off" autocapitalize="off" spellcheck="false" maxlength="24" placeholder="每次开启都会更换">
<button id="pair">连接主机</button></div></section>
<p role="status" id="msg"></p>
<article id="area" hidden><section><label for="pick">发送到 Switch</label><div><input type="file" id="pick"><button id="put">上传</button></div>
<p>每次一个文件，最大 64 MiB。同名文件会保留。</p></section>
<section><div><h2>主机上的文件</h2><button id="refresh">刷新</button></div><ul id="list"></ul></section></article>
<p>传输后请在主机上关闭服务。闲置 10 分钟自动结束。</p></main>
<script nonce="@NONCE@">
'use strict';
const el=id=>document.getElementById(id),msg=el('msg'),input=el('code');
let key='',locked=false;
const size=n=>n<1024?n+' B':n<1048576?(n/1024).toFixed(1)+' KiB':(n/1048576).toFixed(1)+' MiB';
async function task(fn){
 if(locked)return;locked=true;
 document.querySelectorAll('button,input').forEach(b=>b.disabled=true);
 try{await fn()}catch(e){msg.textContent=e instanceof TypeError?'连接中断，请检查主机传输页面。':e.message}
 finally{locked=false;document.querySelectorAll('button,input').forEach(b=>b.disabled=false)}
}
async function request(path,file){
 const r=await fetch(path,{method:file?'PUT':'GET',headers:{'X-Harbor-Key':key},body:file,redirect:'error',cache:'no-store'});
 if(r.status===403){el('gate').hidden=false;el('area').hidden=true;key='';throw Error('临时码不正确或已失效。')}
 if(!r.ok)throw Error((await r.text())||'传输未完成。');
 return r;
}
async function refresh(note){
 const data=await(await request('/api/list')).json(),list=el('list');list.replaceChildren();
 for(const [path,n] of data.files){
  const name=decodeURIComponent(path),row=document.createElement('li'),label=document.createElement('span'),hint=document.createElement('em'),b=document.createElement('button');
  label.textContent=name;hint.textContent=size(n);b.textContent='下载';
  b.onclick=()=>task(async()=>{msg.textContent='正在读取 '+name;
   const blob=await(await request('/file/'+path)).blob();
   if(blob.size!==n)throw Error('文件已发生变化，请刷新后再试。');
   const link=document.createElement('a');link.href=URL.createObjectURL(blob);link.download=name;
   document.body.append(link);link.click();link.remove();setTimeout(()=>URL.revokeObjectURL(link.href),30000);
   msg.textContent='已交给浏览器保存 '+name;
  });
  row.append(label,hint,b);list.append(row);
 }
 el('gate').hidden=true;el('area').hidden=false;input.value='';
 msg.textContent=(note||'已连接。')+' 可下载 '+data.files.length+' 个文件。'+(data.partial?' 已略过部分条目。':'');
}
el('pair').onclick=()=>task(async()=>{key=input.value.toLowerCase().replace(/[ -]/g,'');
 if(!/^[0-9a-f]{16}$/.test(key))throw Error('请输入主机上的 16 位临时码。');await refresh()});
input.onkeydown=e=>{if(e.key==='Enter')el('pair').click()};
el('refresh').onclick=()=>task(()=>refresh());
el('put').onclick=()=>task(async()=>{
 const f=el('pick').files[0];if(!f)throw Error('请先选择文件。');
 if(f.size>67108864)throw Error('文件超过 64 MiB。');
 msg.textContent='正在发送 '+f.name+'，请保持主机传输页面开启。';
 const r=await request('/file/'+encodeURIComponent(f.name),f);
 await r.text();el('pick').value='';await refresh('上传并核对完成。');
});
</script></html>)html";
}
