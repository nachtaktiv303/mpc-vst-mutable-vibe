#!/usr/bin/env python3
"""Run by the port builder after the skin is built: python3 skin_post.py <skin folder>.
 - Q-Link banks follow the screen rows on the MPC Live III (Bank Direction RowTopDown, Q13-16 = top row)
 - POLYPHONY is only shown for the Rings models, LPG DECAY only for the Plaits models
Fails if a page or control it needs is missing."""
import json, os, sys
D=os.path.join(sys.argv[1],'Plugin Skins')
P=json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)),'params.json'))); P=P.get('params',P) if isinstance(P,dict) else P
idx={p['key']:i for i,p in enumerate(P)}
def lfo(n): return [[f'lfo{n}Rate',f'lfo{n}Shape',f'lfo{n}Amount',f'lfo{n}Sync'],[f'lfo{n}Div',f'lfo{n}Wave',f'lfo{n}Target',f'lfo{n}Bipolar']]
def adsr(p): return [p+'Attack',p+'Decay',p+'Sustain',p+'Release']
banks={
 (1,1):[['model','structure','brightness','damping'],['position','lpgDecay','polyphony','octave'],['filterSlope','filterCutoff','filterResonance','filterEnvAmount'],['reverbWet','delayWet','chorusWet','satDrive']],
 (2,1):[['attack','decay','sustain','release'],adsr('env2'),['filterEnvAmount']],
 (2,2):[adsr('env3'),['env3Target','env3Amount'],adsr('env4'),['env4Target','env4Amount']],
 (3,1):lfo(1)+lfo(2), (3,2):lfo(3)+lfo(4),
 (4,1):[['reverbDecay','reverbDamping','reverbHipass','reverbWet'],['chorusRate','chorusDepth','chorusWet','satDrive'],['delayTime','delayFeedback','delayTone','delayWet'],['delaySync','delayDiv']],
 (5,1):[['env5Target','env5Amount','env6Target','env6Amount'],['modwheelTarget','modwheelAmount','aftertouchTarget','aftertouchAmount']],
}
# device numbering (as in 1.1.0, "RowTopDown"): Q13-16 is the top row, Q1-4 the bottom one
def qmap(bs):
    q={n:-1 for n in range(1,17)}
    for b,keys in enumerate(bs):
        for i,k in enumerate(keys): q[13-4*b+i]=idx[k]
    return {f'Q-Link {n}':q[n] for n in range(1,17)}
for f in ('Q-Links.json','Q-Links - 8by1.json'):
    d=json.load(open(f'{D}/{f}')); m=d['Screen Mode Q-Links']['map']
    assert {(e['Tab'],e['SubTab']) for e in m}==set(banks)
    for e in m: e['Q-Links']=qmap(banks[e['Tab'],e['SubTab']]); e['Bank Direction']='RowTopDown'
    d['Program Mode Q-Links']=qmap(banks[1,1])
    json.dump(d,open(f'{D}/{f}','w'),indent=4)
# visibility: Polyphony only on Rings (model 0..5 of 20), LPG Decay only on Plaits (6..19)
rule={idx['polyphony']:'RangedEnabling/0/5/20/Parameter %d'%idx['model'], idx['lpgDecay']:'RangedEnabling/6/19/20/Parameter %d'%idx['model']}
t=json.load(open(D+'/TUI.json')); n=0
def walk(o):
    global n
    if isinstance(o,dict):
        if 'handle remapping' in o and 'bounds' in o:
            for m in o['handle remapping']['map']:
                for p,r in rule.items():
                    if m['value']=='Parameter %d'%p:
                        a=o['bounds'].setdefault('additionalInvalidatingHandles',[])
                        if r not in a: a.append(r); n+=1
                        o['bounds']['showWhenDataModelInvalid']='Hide'
        for v in o.values(): walk(v)
    elif isinstance(o,list):
        for v in o: walk(v)
walk(t); json.dump(t,open(D+'/TUI.json','w'),indent=4)
print('hidden rules added to',n,'components')
assert n>=2, 'POLYPHONY / LPG DECAY controls not found in TUI.json'
