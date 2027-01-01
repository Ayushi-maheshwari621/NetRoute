'use strict';
const $ = id => document.getElementById(id);
const mint = '#5ae6bd';
const icons = {
  flow:'M4 12h5q3 0 3-3V7q0-3 3-3h5M12 9v8q0 3 3 3h5M12 12h8M17 1l3 3-3 3m0 2 3 3-3 3m0 2 3 3-3 3',
  route:'M4 7a2.5 2.5 0 1 0 0-5 2.5 2.5 0 1 0 0 5M6.5 4.5H15a4 4 0 0 1 0 8H8a3.5 3.5 0 0 0 0 7h9M20 22a2.5 2.5 0 1 0 0-5 2.5 2.5 0 1 0 0 5',
  help:'M22 12a10 10 0 1 1-20 0 10 10 0 1 1 20 0M9 9a3 3 0 1 1 5 2.2Q12 12.5 12 14m0 3v.1',
  layers:'m2 7 10-5 10 5-10 5zM2 12l10 5 10-5M2 17l10 5 10-5',
  send:'M22 2 2 10l8 4 4 8zM10 14 22 2',
  pulse:'M1 12h5l4-9 4 18 4-9h5',
  cycle:'M20 10a8 8 0 0 0-14-4L3 9m0-5v5h5m-4 5a8 8 0 0 0 14 4l3-3m0 5v-5h-5',
  client:'M3 4h18v13H3zM1 20h22M7 8l3 2-3 2m5 0h4',
  server:'M3 3h18v7H3zM3 14h18v7H3zM7 6.5h.1M7 17.5h.1m6-11h4m-4 11h4',
  chart:'M4 20v-7M11 20V4M18 20V9',
  reset:'M3 11a9 9 0 1 1 2 7M3 4v7h7',
  history:'M3 11a9 9 0 1 1 2 7M3 4v7h6M12 7v5l4 2',
  sliders:'M2 6h4m4 0h12M2 18h12m4 0h4M6 3h4v6H6zM14 15h4v6h-4z'
};
const icon = name => `<svg aria-hidden="true" viewBox="0 0 24 24"><path d="${icons[name]}"/></svg>`;
document.querySelectorAll('[data-icon]').forEach(el => el.innerHTML = icon(el.dataset.icon));
$('help').onclick = () => $('about').showModal();
$('close').onclick = () => $('about').close();
const servers = [mint,'#80baff','#c5a1ff'].map((color,i) => ({
  color, name:'backend-'+(8001+i), count:0
}));
for (const s of servers) {
  $('nodes').insertAdjacentHTML('beforeend', `<div class="node" style="--c:${s.color}">
    <div class="rack"><i>${icon('server')}</i></div><div><strong>${s.name}</strong><small></small></div><span class="dot"></span></div>`);
  $('bars').insertAdjacentHTML('beforeend', `<div class="barline" style="--c:${s.color}"><span>${s.name}</span>
    <div class="track"><div></div></div><span></span><small></small></div>`);
}
const nodes = [...$('nodes').children];
let failed=0, elapsed=0, active=-1, busy=false, sampled=false;
function wires(animate=false) {
  if ($('traffic').hidden) return;
  const box=$('flow').getBoundingClientRect();
  function point(el) {
    const r=el.getBoundingClientRect();
    return {x:r.left-box.left+r.width/2, y:r.top-box.top+r.height/2, bottom:r.bottom-box.top};
  }
  const c=point(document.querySelector('.device')), p=point(document.querySelector('.core'));
  const mobile=matchMedia('(max-width:680px)').matches;
  const svg=$('wires');
  svg.replaceChildren();
  function line(d,color,delay) {
    const motion=animate && color && !matchMedia('(prefers-reduced-motion: reduce)').matches;
    svg.insertAdjacentHTML('beforeend',`<path d="${d}" fill="none" stroke="${color||'#35475e'}" stroke-width="${color?2:1.5}" ${color?'':'stroke-dasharray="5 5"'}/>
      ${motion?`<circle r="4.5" fill="${color}" visibility="hidden"><set attributeName="visibility" to="visible" begin="${delay}s" dur=".25s"/><animateMotion path="${d}" dur=".25s" begin="${delay}s"/></circle>`:''}`);
  }
  svg.setCurrentTime(0);
  line(`M${c.x} ${c.y} L${p.x} ${p.y}`,active>=0?mint:null,0);
  const start=point($('proxy')).bottom+3;
  const order=[0,1,2].filter(i=>i!==active);
  if(active>=0) order.push(active);
  for (const i of order) {
    const n=point(nodes[i]), mid=(n.x+p.x)/2;
    const d=mobile ? `M${p.x} ${start} C${p.x} ${start+46} ${n.x} ${start+5} ${n.x} ${n.y}` :
      `M${p.x} ${p.y} C${mid} ${p.y} ${mid-55} ${n.y} ${n.x} ${n.y}`;
    line(d,i===active?servers[i].color:null,.25);
  }
}
new ResizeObserver(()=>wires()).observe($('flow'));
function render(animate=false) {
  const ok=servers.reduce((sum,s)=>sum+s.count,0);
  $('total').textContent=ok+failed;
  $('failed').textContent=failed;
  $('avg').textContent=ok?Math.round(elapsed/ok)+' ms':'—';
  servers.forEach((s,i)=>{
    nodes[i].classList.toggle('active',active===i);
    nodes[i].querySelector('small').textContent=s.count+' '+(s.count===1?'response':'responses');
    const bar=$('bars').children[i], percent=ok?100*s.count/ok:0;
    bar.querySelector('.track div').style.width=percent+'%';
    bar.children[2].textContent=s.count;
    bar.lastElementChild.textContent=Math.round(percent)+'%';
  });
  if (!ok && !failed) $('rows').innerHTML='<tr><td colspan="4">Send a request to start.</td></tr>';
  wires(animate);
}
function status(text,tone) {
  $('status').textContent=text;
  $('status').style.setProperty('--tone',tone);
}
async function request() {
  const start=performance.now();
  let code='Error',server;
  try {
    const response=await fetch('/api/request',{cache:'no-store',signal:AbortSignal.timeout(15000)});
    code=response.status;
    if(!response.ok) throw Error();
    const reply=await response.json();
    server=servers.find(s=>s.name===reply.backend && s.name==='backend-'+reply.port);
    if(!server) {code='Invalid';throw Error();}
  } catch { server=null; }
  const ms=Math.round(performance.now()-start);
  active=servers.indexOf(server);
  if(server) {
    server.count++;
    elapsed+=ms;
    status('Connected',mint);
    $('message').textContent=`Last response · ${server.name} in ${ms} ms`;
  } else {
    failed++;
    status('Request failed','#ff9999');
    $('message').textContent='Request failed. Try again in a moment.';
  }
  if($('rows').querySelector('[colspan]')) $('rows').replaceChildren();
  const row=$('rows').insertRow(0);
  for(const text of [new Date().toTimeString().slice(0,8),server?.name||'—',code,ms+' ms'])
    row.insertCell().textContent=text;
  row.cells[1].style.color=server?.color||'#ff9999';
  if(!server) row.cells[2].style.color='#ff9999';
  if($('rows').rows.length>50) $('rows').deleteRow(-1);
  render(true);
}
async function run(n) {
  if(busy) return;
  busy=true;
  const controls=[$('send'),$('batch'),$('clear')];
  controls.forEach(b=>b.disabled=true);
  try {
    for(let i=0;i<n;i++) {
      if(n>1) $('message').textContent=`Sending request ${i+1} of ${n}…`;
      await request();
      if(i+1<n) await new Promise(resolve=>setTimeout(resolve,540));
    }
  } finally {
    controls.forEach(b=>b.disabled=false);
    busy=false;
  }
}
$('send').onclick=()=>run(1);
$('batch').onclick=()=>run(10);
$('clear').onclick=()=>{
  servers.forEach(s=>s.count=0);
  failed=elapsed=0; active=-1;
  $('message').textContent='Session cleared. Send a request to start.';
  render();
};

const coords={A:[52,162],B:[206,67],C:[206,257],D:[394,67],E:[394,257],F:[548,162]};
let edges=[],version=0,route=[];
function drawGraph() {
  const svg=$('map');
  svg.replaceChildren();
  edges.forEach(({a,b,weight,off},i)=>{
    const [x,y]=coords[a], [u,v]=coords[b], mx=(x+u)/2,my=(y+v)/2;
    const hit=route.includes(a+b)||route.includes(b+a);
    const color=off?'#f38e97':hit?mint:'#526882';
    const w=weight>99?62:off?50:38;
    svg.insertAdjacentHTML('beforeend',`<g class="edge" role="button" tabindex="0" aria-label="Edit ${a} to ${b}, ${off?'removed':'weight '+weight}">
      <path d="M${x} ${y}L${u} ${v}" stroke="transparent" stroke-width="26"/>
      <path d="M${x} ${y}L${u} ${v}" stroke="${color}" stroke-width="${hit?4:2}" stroke-dasharray="${off?'7 6':'none'}"/>
      <rect x="${mx-w/2}" y="${my-16}" width="${w}" height="32" rx="9" stroke="${i===Number($('edge').value)?'#fff':color}" stroke-width="2" fill="#162334"/>
      <text x="${mx}" y="${my}">${off?'off':weight}</text></g>`);
    const link=svg.lastElementChild;
    link.onclick=()=>{ $('edge').value=i; selectLink(); $('weight').disabled?$('toggle').focus():$('weight').focus(); };
    link.onkeydown=e=>{if(e.key==='Enter'||e.key===' '){e.preventDefault();link.onclick();}};
  });
  for(const [name,[x,y]] of Object.entries(coords)) {
    const hit=route.includes(name);
    svg.insertAdjacentHTML('beforeend',`<circle cx="${x}" cy="${y}" r="25" fill="${hit?'#15433e':'#1b2a40'}" stroke="${hit?mint:'#59718e'}" stroke-width="2"/><text x="${x}" y="${y}">${name}</text>`);
  }
}
const selected=()=>edges[Number($('edge').value)];
function selectLink() {
  const e=selected();
  $('weight').value=e.weight;
  $('weight').disabled=e.off;
  $('toggle').textContent=e.off?'Restore link':'Remove link';
  drawGraph();
}
async function calculate() {
  const rev=++version;
  route=[]; drawGraph();
  $('path').textContent='Calculating…'; $('cost').textContent=''; $('routeError').textContent='';
  const params=new URLSearchParams({from:$('source').value,to:$('target').value});
  for(const e of edges) params.set(e.a+e.b,e.off?'off':e.weight);
  try {
    const res=await fetch('/api/route?'+params,{signal:AbortSignal.timeout(10000)});
    if(!res.ok) throw Error();
    const {path,cost}=await res.json();
    if(rev!==version)return;
    route=path.join('');
    $('path').textContent=path.length?path.join(' → '):'Unreachable';
    $('cost').textContent=path.length?'Total cost: '+cost+' · '+(path.length-1)+' hops':'Restore a link to reconnect the nodes.';
    drawGraph();
    status('Connected',mint);
  }catch{
    if(rev===version){$('path').textContent='Route unavailable';$('routeError').textContent='Calculation failed. Change a setting or reset to retry.';}
  }
}
async function initGraph() {
  const rev=++version;
  $('routeError').textContent='';
  $('routing').querySelectorAll('select,input,button').forEach(el=>el.disabled=true);
  try {
    const response=await fetch('/api/topology',{signal:AbortSignal.timeout(10000)});
    const graph=await response.json();
    if(rev!==version)return;
    edges=graph.edges.map(e=>({...e,off:false}));
    for(const id of ['source','target']) $(id).replaceChildren(...graph.nodes.map(n=>new Option(n,n)));
    $('target').value='F';
    $('edge').replaceChildren(...edges.map((e,i)=>new Option(e.a+' – '+e.b,i)));
    $('edge').value='3';
    $('routing').querySelectorAll('select,input,button').forEach(el=>el.disabled=false);
    selectLink(); await calculate();
  } catch {
    $('reset').disabled=false;
    $('routeError').textContent='Could not load topology. Reset to retry.';
  }
}
$('edge').onchange=selectLink;
$('source').onchange=$('target').onchange=calculate;
$('toggle').onclick=()=>{selected().off=!selected().off;selectLink();calculate();};
$('weight').onchange=()=>{
  if(!$('weight').checkValidity()) {
    $('weight').reportValidity();
    $('weight').value=selected().weight;
    return;
  }
  selected().weight=Number($('weight').value);
  calculate();
};
$('reset').onclick=initGraph;
function page() {
  const routing=location.hash==='#routing';
  $('routing').hidden=!routing; $('traffic').hidden=routing;
  document.querySelectorAll('nav a').forEach(a=>{
    if(a.dataset.page===(routing?'routing':'traffic')) a.setAttribute('aria-current','page');
    else a.removeAttribute('aria-current');
  });
  if(routing && !edges.length) initGraph();
  if(!routing && !sampled) {sampled=true;render();run(3);}
  window.scrollTo(0,0);
}
window.onhashchange=page;
page();
