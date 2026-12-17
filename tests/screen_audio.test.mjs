import assert from 'node:assert/strict';
import test from 'node:test';
import {ShareSession} from '../screen/frontend/rtc.js';

let Processor;
globalThis.sampleRate=48000;
globalThis.AudioWorkletProcessor=class {
  port={postMessage:m=>{this.metrics=m;}};
};
globalThis.registerProcessor=(name,ctor)=>{assert.equal(name,'native-pcm');Processor=ctor;};
await import('../screen/frontend/pcm-worklet.js');
const push=(p,input)=>p.port.onmessage({data:{type:'pcm',rate:48000,channels:1,buffer:input.buffer}});
function read(p,n){
  const output=new Float32Array(n).fill(-1);
  assert.ok(p.process([],[[output]]));
  return output;
}

test('48 kHz exactly filled blocks: no false underrun, stale sample or wrap-around glitch',()=>{
  const p=new Processor();
  for(let block=0;block<375;++block){
    const input=Int16Array.from({length:128},(_,i)=>(block*128+i+1)%32000);
    push(p,input);
    const output=read(p,input.length);
    for(let i=0;i<input.length;++i)assert.equal(output[i],input[i]/32768);
  }
  assert.equal(p.metrics.underruns,0);
  assert.equal(p.metrics.queuedMs,0);
  push(p,new Int16Array([32767,-32768]));
  assert.deepEqual([...read(p,4)],[32767/32768,-1,0,0]);
  assert.equal(p.underruns,2);
});

test('overload trims old PCM; flush never plays a stale sample',()=>{
  const p=new Processor();
  push(p,new Int16Array(10000).fill(1234));
  assert.equal(p.write-p.read,4800);
  assert.equal(p.dropped,5200);
  p.port.onmessage({data:{type:'flush'}});
  assert.ok(read(p,128).every(x=>x===0));
  assert.doesNotThrow(()=>push(p,new Uint8Array(3)));
});

test('only active forced-relay TURN 486 events produce a redacted capacity notice',t=>{
  for(const policy of ['relay','all']){
    const session=new ShareSession({
      configuration:()=>({iceTransportPolicy:policy,turnUrls:['turn:example.invalid:21113'],turnUsername:'fixture',turnCredential:'example'}),
      peerFactory:()=>({close(){},connectionState:'new'})
    });
    t.after(()=>session.dispose());
    const messages=[];
    session.addEventListener('notice',e=>messages.push(e.detail.message));
    session.updateContext({handler:1,channelID:2,selfID:3,peers:[{id:4,uid:'peer-id'}]});
    session.view={hostID:'4',sessionID:'session-1',token:'token-123'};
    const record=session.makeRecord('4','viewer','session-1','request-1','token-123');
    const pc=session.createPeer(record);
    const event={errorCode:486,url:'turn:example.invalid:21113',errorText:'do-not-echo'};
    pc.onicecandidateerror({...event,errorCode:401});
    pc.onicecandidateerror({...event,url:'stun:example.invalid:21113'});
    assert.equal(messages.length,0);
    pc.onicecandidateerror(event);
    pc.onicecandidateerror(event);
    const expected=policy==='relay'?1:0;
    assert.equal(messages.length,expected);
    if(expected){
      assert.match(messages[0],/486/);
      assert.doesNotMatch(messages[0],/example|do-not-echo|密码/);
    }
    const detached=pc.onicecandidateerror;
    session.removeConnection('4');
    assert.equal(pc.onicecandidateerror,null);
    detached(event);
    assert.equal(messages.length,expected);
  }
});
