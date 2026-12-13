'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm');
const T=require(process.argv[2]),data=JSON.parse(fs.readFileSync(process.argv[3],'utf8')),workerSource=fs.readFileSync(process.argv[4],'utf8');
function verifyAllSets(result,trained=false){
 assert.equal(result.allSets.length,105);assert.equal(new Set(result.allSets.map(s=>s.action)).size,105);
 const reference=result.allSets.find(s=>s.action===result.best),chosen=result.allSets.find(s=>s.action===result.action);
 const ranked=result.allSets.slice().sort((a,b)=>b.ev-a.ev||a.action-b.action);assert.equal(ranked[0].action,result.best);assert(result.comparisonEV>=result.chosenEV);assert(result.improvement>=0);
 assert(Math.abs(reference.ev-result.comparisonEV)<1e-10);assert(Math.abs(chosen.ev-result.chosenEV)<1e-10);assert(Math.abs(chosen.delta+result.improvement)<1e-10);assert(Math.abs(chosen.deltaMargin-result.margin)<1e-10);
 assert.equal(reference.delta,0);assert.equal(reference.deltaMargin,0);
 for(const set of result.allSets){assert(Number.isFinite(set.ev)&&Number.isFinite(set.margin)&&Number.isFinite(set.deltaMargin));assert(set.margin>=0&&set.deltaMargin>=0);assert(Math.abs(set.ev)<=20*(result.opponentCount??1));assert(Math.abs(set.delta-(set.ev-reference.ev))<1e-10);if(!trained)assert.equal(set.frequency,null);}
 if(trained)assert(Math.abs(result.allSets.reduce((sum,s)=>sum+s.frequency,0)-1)<1e-12);
}
assert.equal(T.ACTIONS.length,105);assert.equal(T.indexTable()[(0*5+4)*8+7],6009159);assert.equal(T.crc32(Buffer.from('123456789')),0xcbf43926);
assert.deepEqual(T.parseHand('As Ah Ac 2s 2h 2c Kd'),[0,13,26,1,14,27,51]);assert.throws(()=>T.parseHand('As As 2h 3h 4h 5h 6h'));
function perms(a){if(!a.length)return [[]];return a.flatMap((x,i)=>perms(a.filter((_,j)=>j!==i)).map(p=>[x,...p]));}
for(const [i,f]of data.fixtures.entries()){
 const c=T.canonicalise(f.hand);assert.equal(c.index,f.index);assert.deepEqual(c.masks,f.masks);assert.deepEqual(c.toInput,f.toInput);assert.deepEqual(T.unrank(c.index),f.masks);
 for(let a=0;a<105;a++)assert.equal(T.mappedAction(a,c.toInput),f.inputActions[a]);
 const decoded=T.decodeRecord(f.record,c.masks);for(let a=0;a<105;a++)assert(Math.abs(decoded.policy[a]-f.decoded[a])<1e-12);
 assert.equal(T.payoff(T.evaluateWorld(f.world),f.heroAction,f.opponentAction),f.payoff);
 if(i<8){const physical=Array.from({length:105},(_,a)=>decoded.policy[T.mappedAction(a,c.toCanonical)]);for(const permutation of perms([0,1,2,3])){const changed=f.hand.map(card=>permutation[Math.floor(card/13)]*13+card%13),other=T.canonicalise(changed),p=T.decodeRecord(f.record,other.masks);assert.equal(other.index,c.index);for(let a=0;a<105;a++)assert(Math.abs(p.policy[T.mappedAction(a,other.toCanonical)]-physical[a])<1e-12,'suit-equivariance');}}
}
assert.throws(()=>T.decodeRecord([0,255,0,1,255,0,255,0],T.canonicalise(data.fixtures[0].hand).masks));
// A complete synthetic payload exercises the exact release shape without shipping fake strategy data.
const buffer=new ArrayBuffer(64+T.ROWS*8),bytes=new Uint8Array(buffer),view=new DataView(buffer);bytes.set(Buffer.from('TWTOP4v1'));view.setUint32(8,T.ROWS,true);view.setUint32(12,105,true);view.setUint32(16,8,true);view.setBigUint64(24,1000000000n,true);view.setBigUint64(32,9876543210123456n,true);view.setUint32(40,2,true);view.setUint32(44,8,true);bytes.set([1,2,3,1,1,1],48);
for(let row=0;row<T.ROWS;row++)bytes.set([0,255,255,0,255,0,255,0],64+row*8);
const crc=T.crc32(bytes.subarray(64));view.setUint32(20,crc,true);view.setUint32(60,T.crc32(bytes.subarray(0,60)),true);
const manifest={format:'taiwanese-top4-v1',status:'experimental-trained-average',rowCount:T.ROWS,recordBytes:8,actions:105,indexVersion:'suit-multiset-dp-v1',actionVersion:'top-middle-lex-v1',cardEncoding:'suit*13+rank;shcd;A23456789TJQK',encoding:'four-suit-orbits-original-mass-u8',rules:{boards:2,weights:[1,2,3],scoop:8,jokers:false},source:{iterations:1000000000,tableDigest:'9876543210123456',policy:'average'},payload:{url:'strategy.bin',bytes:buffer.byteLength,crc32:crc.toString(16).padStart(8,'0')}};
const strategy=new T.Strategy(manifest,buffer);assert.equal(strategy.header.digest,'9876543210123456');for(const f of data.fixtures.slice(0,16)){const p=strategy.lookup(f.hand);assert(Math.abs(p.policy.reduce((a,b)=>a+b,0)-1)<1e-12);assert.equal(p.retainedMass,1);}
bytes[64]^=1;assert.throws(()=>new T.Strategy(manifest,buffer),/checksum/);bytes[64]^=1;assert.throws(()=>new T.Strategy({...manifest,rules:{...manifest.rules,scoop:9}},buffer));
(async()=>{
 const messages=[],self={postMessage:message=>messages.push(message)},context={Taiwanese:T,importScripts:()=>{},self,setTimeout,console};vm.runInNewContext(workerSource,context);
 const hand=data.fixtures[0].hand;await self.onmessage({data:{type:'grade',id:1,hand,action:0,selection:16,holdout:32,seed:41}});
 const result=messages.find(m=>m.type==='graded');assert(result);assert.equal(result.mode,'demo');verifyAllSets(result);assert.equal(result.holdout,32);assert(result.margin>=0&&Math.abs(result.improvement)<=40);assert.equal(new Set([...result.reveal.hero,...result.reveal.opponent,...result.reveal.boards.flat()]).size,24);
 messages.length=0;await self.onmessage({data:{type:'grade',id:3,hand,action:0,opponentCount:2,selection:16,holdout:32,seed:456}});
 const multi=messages.find(m=>m.type==='graded');assert(multi);assert.equal(multi.opponentCount,2);verifyAllSets(multi);assert.equal(multi.reveal.opponents.length,2);const all=[...hand,...multi.reveal.opponents.flatMap(o=>o.hand),...multi.reveal.boards.flat()];assert.equal(all.length,31);assert.equal(new Set(all).size,31);let total=0;for(const o of multi.reveal.opponents){const expected=T.payoff(T.evaluateWorld({hero:hand,opponent:o.hand,boards:multi.reveal.boards}),0,o.action,true);assert.equal(expected.points,o.outcome.points);assert.deepEqual(expected.rows,o.outcome.rows);total+=expected.points;}assert.equal(multi.reveal.outcome.points,total);assert(Math.abs(multi.improvement)<=80);assert(Number.isFinite(multi.margin));
 messages.length=0;await self.onmessage({data:{type:'grade',id:4,hand,action:0,opponentCount:3,selection:16,holdout:32}});assert(messages.some(m=>m.type==='error'));
 const one=T.world(hand,T.rng(41)),shared=T.evaluateTable(one);assert.deepEqual(shared[0],T.evaluateWorld(one));assert.throws(()=>T.world(hand,T.rng(1),0));assert.throws(()=>T.evaluateTable({...one,opponents:[one.hero]}));
 messages.length=0;const pending=self.onmessage({data:{type:'grade',id:2,hand,action:1,selection:128,holdout:512,seed:42}});await self.onmessage({data:{type:'cancel'}});await pending;assert(!messages.some(m=>m.type==='graded'&&m.id===2));
 console.log('Browser/C++ index, action mapping, suit symmetry, payoff, full format/CRC two-opponent dealing/scoring and worker cancellation checks passed.');
})().catch(error=>{console.error(error);process.exitCode=1;});
