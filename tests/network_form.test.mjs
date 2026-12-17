// Run with Node.js 22+; exercise the real WebView submit handler offline.
import assert from 'node:assert/strict';
import test from 'node:test';
import {peerConfiguration} from '../screen/frontend/rtc.js';

class Element extends EventTarget {
  value=''; open=false; textContent='';
  classList={add(){},remove(){},toggle(){}};
  children=[{classList:this.classList},{}];
  setAttribute(){} append(){} replaceChildren(){} add(){}
  showModal(){this.open=true;}
  close(){this.open=false;}
}
const elements=new Map();
function $(id){if(!elements.has(id)) elements.set(id,new Element());return elements.get(id);}
globalThis.document={getElementById:$,querySelector:$,querySelectorAll:()=>[],createElement:()=>new Element()};
globalThis.Option=Element;
const sent=[];
const bridge=Object.assign(new EventTarget(),{postMessage(m){sent.push(m);}});
globalThis.window=Object.assign(new EventTarget(),{chrome:{webview:bridge}});
const realTimeout=globalThis.setTimeout;
globalThis.setTimeout=(fn,ms)=>realTimeout(fn,ms).unref();
const {session}=await import('../screen/frontend/app.js');
const host='[2001:db8::1]',scope='turn-scope-v1:'+'a'.repeat(64);
function receive(data){bridge.dispatchEvent(new MessageEvent('message',{data}));}
function bootstrap(extra={},saved=false){
  receive({type:'bootstrap',handler:1,selfID:2,channelID:3,peers:[],networkSaved:saved,networkConfig:{
    automaticHost:host,automaticTurn:true,automaticStun:true,
    observedTargetScope:scope,turnUrls:['turn:'+host+':21113?transport=udp'],...extra
  }});
}
function submit(url='',user='demo',pass='example',policy='relay'){
  $('networkButton').dispatchEvent(new Event('click'));
  $('turnUrls').value=url;$('turnUsername').value=user;$('turnCredential').value=pass;
  $('iceTransportPolicy').value=policy;
  sent.length=0;
  $('networkForm').dispatchEvent(Object.assign(new Event('submit',{cancelable:true}),{submitter:{value:'save'}}));
  return sent.find(m=>m.type==='saveNetworkConfig');
}
test('automatic destination, credentials, forced relay and native acknowledgement',t=>{
  t.after(()=>{session.dispose();globalThis.setTimeout=realTimeout;});
  bootstrap();
  const automatic=submit('','demo','example\r\n');
  assert.ok(automatic,'empty URL with a resolved TS target must reach the native save handler');
  assert.deepEqual(automatic.config.turnUrls,[],'do not pin or invent an endpoint');
  assert.equal(automatic.observedTargetScope,scope);
  assert.equal(automatic.config.turnCredential,'example');
  assert.equal(automatic.config.iceTransportPolicy,'relay');
  assert.ok($('networkDialog').open,'do not report success before the native save');
  receive({type:'error',message:'save failed'});
  assert.equal($('toast').textContent,'save failed');
  assert.ok($('networkDialog').open);
  bootstrap({turnUsername:'demo',turnCredential:'example',iceTransportPolicy:'relay'},true);
  assert.ok(!$('networkDialog').open);
  assert.equal(session.configuration().turnUrls[0],'turn:'+host+':21113?transport=udp');
  assert.equal(peerConfiguration(session.configuration()).iceServers.at(-1).credential,'example');
  assert.equal(submit('','demo',' spaced ').config.turnCredential,' spaced ');
  assert.equal(submit('','','example'),undefined);
  assert.equal(submit('','demo','  '),undefined);
  assert.equal(submit('not-a-turn-url'),undefined);
  assert.equal(submit('','汉'.repeat(342),'fixture'),undefined);
  assert.equal(submit('','fixture','汉'.repeat(683)),undefined);
  assert.equal(submit(Array(9).fill('turn:relay.example').join('\n')),undefined);
  bootstrap({automaticHost:'',observedTargetScope:'',turnUrls:[]});
  assert.equal(submit(),undefined,'no implicit relay without an observed destination');
  assert.ok(submit('','','','all'),'direct mode may omit credentials');
  const manual=submit('TURNS:relay.example:5349?transport=tcp');
  assert.deepEqual(manual.config.turnUrls,['turns:relay.example:5349?transport=tcp']);
  assert.throws(()=>peerConfiguration({...manual.config,turnUrls:[]}),/TURN/);
  assert.throws(()=>peerConfiguration({...manual.config,turnCredential:''}),/TURN/);
  bootstrap({automaticHost:'new.example',turnUrls:['turn:new.example:21113?transport=udp'],observedTargetScope:'turn-scope-v1:'+'b'.repeat(64)});
  assert.equal($('turnCredential').value,'','clear the open form when the target changes');
});
