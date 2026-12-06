#!/usr/bin/env python3
"""Offline build-order timeline from native agent-seat receipts; not an engine replay."""
import argparse
from collections import Counter
import gzip
import hashlib
import json
from pathlib import Path
from agent_seat import trace_path

HOUSES = ('Harkonnen', 'Atreides', 'Ordos', 'Fremen', 'Sardaukar', 'Mercenary',
          'Neutral', 'Rebels', 'Custom', 'Wildspade', 'Kleshmersh', 'Tharpique')


def file_sha256(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(65536), b''):
            digest.update(chunk)
    return digest.hexdigest()


def json_rows(path):
    with (gzip.open(path, 'rt') if path.suffix == '.gz' else path.open()) as stream:
        for line in stream:
            yield json.loads(line)


def watch_data(folder):
    folder = Path(folder)
    final = json.loads((folder / 'score.json').read_text())
    native_path = trace_path(folder)
    snapshots, pending, orders, events, names = {}, {}, [], {}, {}
    current_cycle = 0
    for row in json_rows(native_path):
        data, kind = row['data'], row['kind']
        if kind in ('state', 'observed', 'end', 'disconnect'):
            if data['game_id'] != final['game_id']:
                raise ValueError('Native states and score belong to different games')
            current_cycle = data['cycle']
            snapshots[current_cycle] = dict(digest=data['digest'], buildings=data['buildings'],
                                            economy=data['economy'], army=data.get('army', {}))
            for collection in ('buildings', 'builders'):
                for building in data.get(collection, []):
                    names[building['item']] = building['name']
                    for option in building.get('options', []):
                        names[option['item']] = option['name']
            for item, unit in data.get('unit_stats', {}).get('types', {}).items():
                names[int(item)] = unit['name']
            for event in data.get('management', {}).get('events', []):
                events[(event['event'], event['id'], event['cycle'])] = event
        elif kind == 'orders':
            if data['game_id'] != final['game_id']:
                raise ValueError('Native orders and score belong to different games')
            pending[row['turn_id']] = (current_cycle, data['orders'])
        elif kind == 'results':
            cycle, batch = pending.pop(row['turn_id'])
            if len(batch) != len(data['results']):
                raise ValueError('Order batch and native receipt lengths differ')
            orders.extend(dict(cycle=cycle, turn=row['turn_id'], order=o, result=r)
                          for o, r in zip(batch, data['results']))
    if pending:
        raise ValueError('An order batch has no native receipt')
    if not snapshots or max(snapshots) != final['cycle'] or snapshots[final['cycle']]['digest'] != final['digest']:
        raise ValueError('Final native checkpoint does not match score.json')
    produced = {e['id'] for e in events.values() if e['event'] == 'produced'}
    timeline, built = [], Counter()
    for event in sorted(events.values(), key=lambda e: (e['cycle'], e['id'], e['event'])):
        kind = event['event']
        if kind == 'added' and event['id'] in produced and not event['structure']:
            continue  # The producer and object observer can report the same physical birth.
        if kind == 'produced' or (kind == 'added' and event['structure']):
            label = 'Building completed' if event['structure'] else 'Unit produced'
            built[event['name']] += 1
        elif kind == 'added':
            label = 'Arrived (not factory production)'
        elif kind == 'lost':
            label = 'Lost'
        elif kind == 'repair_completed':
            label = 'Repair completed'
        else:
            continue
        timeline.append(dict(cycle=event['cycle'], label=label, name=event['name'],
                             id=event['id'], at=event['at'], builder=event.get('builder')))
    notes = []
    if (folder / 'model-turns.jsonl').exists():
        for row in json_rows(folder / 'model-turns.jsonl'):
            if row['game_id'] != final['game_id']:
                raise ValueError('Model decisions and native receipts belong to different games')
            notes.append(dict(cycle=row['cycle'], text=row.get('notes', '')))
    frames = [dict(cycle=cycle, buildings=s['buildings'], credits=s['economy']['credits'],
                   harvesters=s['economy']['harvesters'], refineries=s['economy']['refineries'],
                   army=s.get('army', {})) for cycle, s in sorted(snapshots.items())]
    run = final.get('run', {})
    return dict(game_id=final['game_id'], house=HOUSES[final['house']],
                model=run.get('reported_model') or run.get('model') or run.get('engine', 'unknown'),
                opponent=run.get('opponent', 'see original game setup'),
                outcome=final['outcome'], execution_status=final.get('execution_status', 'unknown'),
                cycle=final['cycle'], seconds=final['seconds'], digest=final['digest'],
                build_sha=run.get('build_sha'), seed=run.get('seed'), mod=run.get('mod'),
                fog=final['fog'], map=run.get('map'), frames=frames, events=timeline,
                orders=orders, names=names, notes=notes, built=dict(sorted(built.items())),
                native_trace=native_path.name,
                sources={name: file_sha256(folder / name) for name in ('score.json', native_path.name)})


PAGE = r'''<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>DuneCity agent build timeline</title>
<style>
:root{color-scheme:dark;font-family:system-ui,sans-serif;background:#131821;color:#edf0f5;line-height:1.45}
body{max-width:1180px;margin:24px auto;padding:0 18px}h1{font-size:1.8rem;margin-bottom:4px}h2{font-size:1.15rem}small,.muted{color:#adb8c9}
button,select,input{font:inherit}button,select{background:#27364b;color:inherit;border:1px solid #58708f;border-radius:6px;padding:7px 12px;cursor:pointer}
.controls{display:flex;gap:12px;align-items:center;position:sticky;top:0;background:#131821;padding:12px 0;z-index:2;flex-wrap:wrap}input[type=range]{flex:1;min-width:160px}
.card{background:#1b2330;border:1px solid #344256;border-radius:10px;padding:16px;margin:16px 0}.grid{display:grid;grid-template-columns:1fr 1fr;gap:16px}.grid .card{margin:0}
canvas{width:100%;height:auto;background:#202b39;border-radius:6px}table{border-collapse:collapse;width:100%;font-size:.9rem}th,td{text-align:left;border-bottom:1px solid #344256;padding:7px;vertical-align:top}th{color:#b7c9e0}tr.future{opacity:.4}tr.current{background:#28405c}pre{white-space:pre-wrap;overflow-wrap:anywhere;font-family:inherit;margin:0}
.scroll{max-height:440px;overflow:auto}summary{cursor:pointer}.warning{border-left:4px solid #e0b16d;padding-left:12px}
@media(max-width:760px){.grid{grid-template-columns:1fr}body{margin:12px auto}.controls{gap:7px}}
</style>
<h1>What the agent built</h1><p id="subtitle"></p>
<p class="warning"><strong>Build-order timeline, not a game replay or video.</strong> This file reads the original game's receipts. It shows our buildings, actual production, accepted/rejected orders and the agent's notes. It does not simulate battles or animate units. No game installation or internet is needed.</p>
<div class="controls"><button id="play" type="button">Play timeline</button><label>Speed <select id="speed"><option value="1">1×</option><option value="4">4×</option><option value="16" selected>16×</option><option value="60">60×</option></select></label><input id="time" aria-label="Game time" type="range" min="0" value="0" step="0.016"><strong id="clock"></strong><button id="end" type="button">End</button></div>
<div class="grid"><section class="card"><h2>Our base · <span id="house"></span></h2><canvas id="base" width="700" height="500" aria-label="Schematic of recorded building positions"></canvas><p class="muted">Building origins only: labels are object IDs, not full building footprints. No terrain, fog or unit positions are reconstructed. View is fixed on our base.</p><div id="legend"></div></section>
<section class="card"><h2>Recorded position</h2><p id="snapshot"></p><p id="economy"></p><h2>Army present</h2><p id="army"></p><h2>Agent's latest notes <small>(intent, not a completion claim)</small></h2><pre id="notes"></pre></section></div>
<section class="card"><h2>Actual completions and losses</h2><p class="muted">Full game shown below; future rows are dimmed. “Arrived” is separate from paid factory production, including free refinery harvesters. Each row is one physical object. Click a row to jump there.</p><div class="scroll"><table><thead><tr><th>Game time</th><th>What happened</th><th>Item</th><th>Object / producer</th><th>Position</th></tr></thead><tbody id="events"></tbody></table></div></section>
<section class="card"><h2>What the agent ordered</h2><p class="muted">Accepted orders are instructions, not proof of completion. Notes may describe plans the agent never carried out.</p><div class="scroll"><table><thead><tr><th>Game time</th><th>Producer</th><th>Order</th><th>Receipt</th></tr></thead><tbody id="orders"></tbody></table></div></section>
<details class="card"><summary>Final totals and provenance</summary><p id="totals"></p><p id="provenance"></p><p class="muted">Verified means the final native log checkpoint agrees with score.json; this is not an independent re-simulation of the game. Starting buildings are not counted as agent-built.</p></details>
<noscript>Enable JavaScript to use the timeline.</noscript><script type="application/json" id="data">__DATA__</script>
<script>
'use strict';
const d=JSON.parse(document.getElementById('data').textContent), $=id=>document.getElementById(id);
const clock=s=>`${Math.floor(s/60)}:${Math.floor(s%60).toString().padStart(2,'0')}`;
$('subtitle').textContent=`${d.model} · ${d.house} vs ${d.opponent} · ${d.mod} · seed ${d.seed} · final result: ${d.outcome} at ${clock(d.seconds)} (${d.execution_status})`;
$('house').textContent=d.house;$('time').max=d.seconds;
$('totals').textContent='Completed during the game: '+Object.entries(d.built).map(([name,n])=>`${n} ${name}`).join(', ')+'.';
$('provenance').textContent=`Game ${d.game_id}. Final cycle ${d.cycle}; native digest ${d.digest}. Build ${d.build_sha || 'unreported'}. Fog ${d.fog?'on':'off'}. Map: ${d.map}. SHA-256 score.json ${d.sources['score.json']}; ${d.native_trace} ${d.sources[d.native_trace]}.`;
function cell(row,text){const td=document.createElement('td');td.textContent=text;row.append(td);}
function table(id,rows,values){return rows.map(r=>{const tr=document.createElement('tr');tr.dataset.cycle=r.cycle;for(const value of values(r))cell(tr,value);tr.addEventListener('click',()=>{stop();$('time').value=r.cycle*.016;draw();});$(id).append(tr);return tr;});}
const eventRows=table('events',d.events,e=>[clock(e.cycle*.016),e.label,e.name,`#${e.id}${e.builder==null?'':` / #${e.builder}`}`,e.at.join(', ')]);
const orderRows=table('orders',d.orders,e=>{const o=e.order;let text=o.op+(o.item==null?'':' '+(d.names[o.item] || `item ${o.item}`));if(o.at)text+=` at ${o.at.join(', ')}`;if(o.plan_id!=null)text+=` plan #${o.plan_id}`;if(o.plan_ids)text+=` plans ${o.plan_ids.join(', ')}`;if(o.enabled!=null)text+=o.enabled?' on':' off';return[clock(e.cycle*.016),`#${o.builder}`,text,e.result.ok?'Accepted':`Rejected: ${e.result.reason}`];});
const startIDs=new Set(d.frames[0].buildings.map(b=>b.id)), all=d.frames.flatMap(f=>f.buildings);
const minX=Math.min(...all.map(b=>b.at[0]))-2,maxX=Math.max(...all.map(b=>b.at[0]))+3,minY=Math.min(...all.map(b=>b.at[1]))-2,maxY=Math.max(...all.map(b=>b.at[1]))+3;
const canvas=$('base'),ctx=canvas.getContext('2d'),scale=Math.min((canvas.width-60)/(maxX-minX),(canvas.height-60)/(maxY-minY));
const xy=at=>[30+(at[0]-minX)*scale,30+(at[1]-minY)*scale];
function draw(){
 const seconds=Number($('time').value),cycle=Math.round(seconds/.016),f=d.frames.findLast(f=>f.cycle<=cycle) || d.frames[0];
 $('clock').textContent=clock(seconds)+' / '+clock(d.seconds);$('snapshot').textContent=`Last observed at ${clock(f.cycle*.016)} (cycle ${f.cycle}); snapshots are not interpolated.`;
 $('economy').textContent=`${Math.round(f.credits)} credits · ${f.refineries} refineries · ${f.harvesters} harvesters · ${f.buildings.length} buildings standing`;
 $('army').textContent=Object.values(f.army).map(u=>`${u.count} ${u.name}`).join(', ') || 'No units recorded.';
 const note=d.notes.findLast(n=>n.cycle<=cycle);$('notes').textContent=note?note.text:'No model notes yet.';
 ctx.clearRect(0,0,canvas.width,canvas.height);ctx.font='11px system-ui';ctx.fillStyle='#91a5be';
 for(let x=Math.ceil(minX);x<=maxX;x++){const [px]=xy([x,minY]);ctx.strokeStyle='#304054';ctx.beginPath();ctx.moveTo(px,20);ctx.lineTo(px,canvas.height-20);ctx.stroke();ctx.fillText(x,px-4,14);}
 for(let y=Math.ceil(minY);y<=maxY;y++){const [,py]=xy([minX,y]);ctx.strokeStyle='#304054';ctx.beginPath();ctx.moveTo(20,py);ctx.lineTo(canvas.width-20,py);ctx.stroke();ctx.fillText(y,2,py+4);}
 const latest=d.events.filter(e=>e.label==='Building completed' && e.cycle<=cycle && e.cycle>cycle-625);
 for(const b of f.buildings){const [x,y]=xy(b.at);ctx.fillStyle=startIDs.has(b.id)?'#95a8bf':'#66dfb6';ctx.beginPath();ctx.arc(x,y,Math.max(5,scale*.3),0,Math.PI*2);ctx.fill();if(latest.some(e=>e.id===b.id)){ctx.strokeStyle='#ffe486';ctx.lineWidth=3;ctx.stroke();}ctx.fillStyle='#fff';ctx.fillText('#'+b.id,x+7,y-6);}
 $('legend').textContent='Grey = starting building; green = added during this game. '+f.buildings.map(b=>`#${b.id} ${b.name}`).join(' · ');
 for(const rows of [eventRows,orderRows]){let last=-1;rows.forEach((r,i)=>{const future=Number(r.dataset.cycle)>cycle;r.classList.toggle('future',future);r.classList.remove('current');if(!future)last=i;});if(last>=0)rows[last].classList.add('current');}
}
let playing=false,previous=0,cursor=0,animation;
function stop(){playing=false;cancelAnimationFrame(animation);$('play').textContent='Play timeline';}
function tick(now){if(!playing)return;cursor=Math.min(d.seconds,cursor+(now-previous)/1000*Number($('speed').value));previous=now;$('time').value=cursor;draw();if(cursor>=d.seconds)stop();else animation=requestAnimationFrame(tick);}
$('play').addEventListener('click',()=>{if(playing){stop();return;}if(Number($('time').value)>=d.seconds)$('time').value=0;cursor=Number($('time').value);playing=true;previous=performance.now();$('play').textContent='Pause';animation=requestAnimationFrame(tick);});
$('time').addEventListener('input',()=>{cursor=Number($('time').value);draw();});$('end').addEventListener('click',()=>{stop();$('time').value=d.seconds;draw();});draw();
</script></html>
'''


def write_watch_page(folder, output=None):
    folder = Path(folder)
    data = watch_data(folder)
    output = Path(output) if output else folder / 'watch.html'
    output.parent.mkdir(parents=True, exist_ok=True)
    # Prevent notes or item names from closing the inert JSON script element.
    encoded = json.dumps(data, ensure_ascii=False, separators=(',', ':'), allow_nan=False)
    encoded = encoded.replace('&', '\\u0026').replace('<', '\\u003c').replace('>', '\\u003e')
    output.write_text(PAGE.replace('__DATA__', encoded), encoding='utf-8')
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('results', type=Path, help='Game containing score.json and turns.jsonl[.gz]')
    parser.add_argument('--output', type=Path, help='Default: RESULTS/watch.html')
    args = parser.parse_args()
    print(write_watch_page(args.results, args.output))


if __name__ == '__main__':
    main()
