#pragma once

// Pagina unica. Todo texto vindo da master entra via textContent (nunca
// innerHTML), entao um evento com "<script>" no texto aparece como texto.
static const char PAGINA_HTML[] = R"HTML(<!doctype html>
<html lang="pt-BR"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Master do semaforo</title>
<style>
:root{--bg:#fff;--fg:#111;--mut:#666;--bd:#ccc;--seg:#b00020;--err:#b00020;--av:#9a6700}
@media(prefers-color-scheme:dark){:root{--bg:#161616;--fg:#eee;--mut:#999;--bd:#444;--seg:#ff8a80;--err:#ff8a80;--av:#ffd54f}}
body{background:var(--bg);color:var(--fg);font:15px system-ui,sans-serif;margin:0 auto;max-width:900px;padding:16px}
h1{font-size:20px;margin:0 0 12px}h2{font-size:15px;margin:18px 0 6px;color:var(--mut);text-transform:uppercase;letter-spacing:.04em}
table{border-collapse:collapse;width:100%}th,td{text-align:left;padding:6px 8px;border-bottom:1px solid var(--bd)}
tr.mudo td{color:var(--err);font-weight:600}
button{font:inherit;padding:8px 14px;margin-right:8px;border:1px solid var(--bd);border-radius:6px;background:transparent;color:var(--fg);cursor:pointer}
#log div{padding:3px 0;border-bottom:1px solid var(--bd);font:13px ui-monospace,monospace}
.nseguranca{color:var(--seg);font-weight:600}.nerro{color:var(--err)}.naviso{color:var(--av)}
#st{color:var(--mut);font-size:13px}
</style></head><body>
<h1>Master do semaforo <span id="st"></span></h1>
<h2>Nos</h2>
<table id="nos"><thead><tr><th>node</th><th>fase</th><th>na fase</th><th>mismatch</th><th>tensao V / A / R (mV)</th><th>ultimo status</th></tr></thead><tbody></tbody></table>
<h2>Barramento CAN</h2><div id="can">-</div>
<h2>Operador</h2>
<button id="bReset">Reset</button><button id="bFs">Fail-safe</button>
<h2>Eventos</h2><div id="log"></div>
<script>
const H={'X-Master':'1'};
async function get(p){const r=await fetch(p,{headers:H,cache:'no-store'});if(!r.ok)throw new Error(r.status);return r.json();}
async function post(p){const r=await fetch(p,{method:'POST',headers:H});if(!r.ok)throw new Error(r.status);return r.json();}
function td(t){const c=document.createElement('td');c.textContent=t;return c;}
let ultimo=0;
async function atualiza(){
  try{
    const e=await get('/api/estado');
    const tb=document.querySelector('#nos tbody');tb.replaceChildren();
    for(const n of e.nos){
      const tr=document.createElement('tr');
      tr.append(td(n.id),td(n.fase+(n.fase==='FAIL_SAFE'?' ('+(['-','LOCAL','REMOTO','SYNC_PERDIDO','PAR_SILENCIOSO'][n.motivo]||'?')+')':'')),td(n.t+' ms'),td('0x'+n.mismatch.toString(16).padStart(2,'0')),
                td(['verde','amarelo','vermelho'].map((c,i)=>(n.mvok&(1<<i))?n.mv[i]:'-').join(' / ')),
                td(n.idade<0?'nunca':(n.idade/1000).toFixed(1)+' s'));
      if(n.mudo)tr.className='mudo';
      tb.append(tr);
    }
    const c=e.can;
    document.getElementById('can').textContent=
      'estado='+c.estado+'  tx_err='+c.tx_err+'  rx_err='+c.rx_err+'  erros_barramento='+c.bus_err+
      '  tx_falhos='+c.tx_falhos+'  rx_perdidos='+c.rx_perdidos+'  arb_perdida='+c.arb_perdida;
    const l=await get('/api/logs?desde='+ultimo);
    const box=document.getElementById('log');
    if(l.ultimo<ultimo)box.replaceChildren();
    for(const ev of l.eventos){
      const d=document.createElement('div');d.className='n'+ev.n;
      d.textContent='['+(ev.t/1000).toFixed(1)+'s] '+ev.n+': '+ev.m;
      box.prepend(d);
    }
    ultimo=l.ultimo;
    while(box.childElementCount>300)box.lastChild.remove();
    document.getElementById('st').textContent='';
  }catch(err){document.getElementById('st').textContent='(sem resposta: '+err.message+')';}
}
document.getElementById('bReset').onclick=async()=>{if(confirm('Mandar RESET aos nos?'))try{await post('/api/reset');}catch(e){alert('falhou: '+e.message);}};
document.getElementById('bFs').onclick=async()=>{if(confirm('Forcar FAIL-SAFE em toda a rede?'))try{await post('/api/failsafe');}catch(e){alert('falhou: '+e.message);}};
atualiza();setInterval(atualiza,1000);
</script></body></html>)HTML";
