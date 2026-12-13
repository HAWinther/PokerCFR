 'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm');
const Natural=require(process.argv[2]),J=Natural.createVariant(true),data=JSON.parse(fs.readFileSync(process.argv[3])),workerSource=fs.readFileSync(process.argv[4],'utf8');
function verifyAllSets(result,trained=false){
 assert.equal(result.allSets.length,105);assert.equal(new Set(result.allSets.map(s=>s.action)).size,105);
 const reference=result.allSets.find(s=>s.action===result.best),chosen=result.allSets.find(s=>s.action===result.action);
 const ranked=result.allSets.slice().sort((a,b)=>b.ev-a.ev||a.action-b.action);assert.equal(ranked[0].action,result.best);assert(result.comparisonEV>=result.chosenEV);assert(result.improvement>=0);
 assert(Math.abs(reference.ev-result.comparisonEV)<1e-10);assert(Math.abs(chosen.ev-result.chosenEV)<1e-10);assert(Math.abs(chosen.delta+result.improvement)<1e-10);assert(Math.abs(chosen.deltaMargin-result.margin)<1e-10);
 assert.equal(reference.delta,0);assert.equal(reference.deltaMargin,0);
 for(const set of result.allSets){assert(Number.isFinite(set.ev)&&Number.isFinite(set.margin)&&Number.isFinite(set.deltaMargin));assert(set.margin>=0&&set.deltaMargin>=0);assert(Math.abs(set.ev)<=20*(result.opponentCount??1));assert(Math.abs(set.delta-(set.ev-reference.ev))<1e-10);if(!trained)assert.equal(set.frequency,null);}
 if(trained)assert(Math.abs(result.allSets.reduce((sum,s)=>sum+s.frequency,0)-1)<1e-12);
}
assert.equal(J.ROWS,7106606);assert.equal(J.DECK_SIZE,54);
assert.deepEqual(J.parseHand('J1 J2 As Ah Kd Qh 2c'),[52,53,0,13,51,24,27]);
assert.throws(()=>Natural.parseHand('J1 J2 As Ah Kd Qh 2c'));assert.throws(()=>J.parseHand('J1 J1 As Ah Kd Qh 2c'));
for(const f of data.fixtures){
 const c=J.canonicalise(f.hand);assert.equal(c.index,f.index);assert.equal(c.jokers,f.jokers);assert.deepEqual(c.masks,f.masks);assert.deepEqual(c.toInput,f.toInput);assert.deepEqual(J.unrank(c.index),f.masks);
 const decoded=J.decodeRecord(f.record,c.masks,c.jokers);for(let a=0;a<105;a++)assert(Math.abs(decoded.policy[a]-f.decoded[a])<1e-12);
 const table=J.evaluateWorld(f.world);for(let a=0;a<105;a++)for(let b=0;b<105;b++)assert.equal(J.payoff(table,a,b),f.matrix[a*105+b]);
 if(c.jokers===2){const swap=f.hand.map(card=>card===52?53:card===53?52:card),other=J.canonicalise(swap),p=J.decodeRecord(f.record,other.masks,other.jokers);assert.equal(other.index,c.index);for(let a=0;a<105;a++)assert.equal(p.policy[J.mappedAction(a,other.toCanonical)],decoded.policy[J.mappedAction(a,c.toCanonical)]);}
}
// The native and independent browser ranks must agree on every ordering and tie.
const ordered=data.fives.map(f=>({rank:BigInt(f.rank),score:J.five(f.cards)})).sort((a,b)=>a.rank<b.rank?-1:a.rank>b.rank?1:0);
for(let i=1;i<ordered.length;i++){const a=ordered[i-1],b=ordered[i];assert.equal(Math.sign(b.score-a.score),b.rank===a.rank?0:1);}
// Independent exhaustive substitutions do not use the browser category completion.
function oracle(cards){const pos=cards.flatMap((c,i)=>c>=52?[i]:[]),used=new Set(cards.filter(c=>c<52)),v=cards.slice();let best=0;for(let a=0;a<52;a++)if(!used.has(a)){v[pos[0]]=a;if(pos.length===1)best=Math.max(best,Natural.five(v));else for(let b=a+1;b<52;b++)if(!used.has(b)){v[pos[1]]=b;best=Math.max(best,Natural.five(v));}}return best;}
for(const f of data.fives.filter(f=>f.cards.some(c=>c>=52)).slice(0,160))assert.equal(J.five(f.cards),oracle(f.cards));
const royal=[0,12,11,10,9];assert.equal(J.five([52,12,11,10,9]),Natural.five(royal));assert.equal(J.five([52,53,11,10,9]),Natural.five(royal));
assert.equal(J.five([52,0,13,26,39]),Natural.five([0,13,26,39,12]));assert.equal(J.five([52,53,0,13,26]),Natural.five([0,13,26,39,12]));
const omittedHand=J.parseHand('J1 Ks 2h 3h 4h 5h 6h'),omittedBoard=[0,11,10,9,47],a=J.actionId(4,[5,6]);assert.equal(J.parts(omittedHand,omittedBoard)[a][2],Natural.five(royal));
for(const bad of [[52,52,0,1,2],[54,53,0,1,2],[52,53,0,0,1]])assert.throws(()=>J.five(bad));
for(let i=0;i<1000;i++){const w=J.world(J.randomHand(J.rng(i)),J.rng(1000+i),2),all=[...w.hero,...w.opponents.flat(),...w.boards.flat()];assert.equal(new Set(all).size,31);assert(w.boards.flat().every(c=>c<52));}
// Both complete file shapes: format separation, flags, size, CRC and source identity.
function synthetic(model){const buffer=new ArrayBuffer(64+model.ROWS*8),bytes=new Uint8Array(buffer),v=new DataView(buffer),j=model.jokers;bytes.set(Buffer.from(j?'TWJTOPv1':'TWTOP4v1'));v.setUint32(8,model.ROWS,true);v.setUint32(12,105,true);v.setUint32(16,8,true);v.setBigUint64(24,5000000000n,true);v.setBigUint64(32,17n,true);v.setUint32(40,2,true);v.setUint32(44,8,true);bytes.set([1,2,3,1,1,1],48);if(j)bytes.set([2,1,1],54);for(let row=0;row<model.ROWS;row++)bytes.set([0,255,255,0,255,0,255,0],64+row*8);const crc=model.crc32(bytes.subarray(64));v.setUint32(20,crc,true);v.setUint32(60,model.crc32(bytes.subarray(0,60)),true);const manifest={format:j?'taiwanese-joker-top4-v1':'taiwanese-top4-v1',status:'experimental-trained-average',rowCount:model.ROWS,recordBytes:8,actions:105,indexVersion:j?'joker-suit-multiset-dp-v1':'suit-multiset-dp-v1',actionVersion:'top-middle-lex-v1',cardEncoding:'suit*13+rank;shcd;A23456789TJQK'+(j?';52,53=jokers':''),encoding:'four-suit-orbits-original-mass-u8',rules:{boards:2,weights:[1,2,3],scoop:8,jokers:j,...j?{privateDeck:54,boardsNaturalOnly:true,wildRule:'legal-final-five-v1'}:{}},source:{iterations:5000000000,tableDigest:'17',policy:'average'},payload:{url:'strategy.bin',bytes:buffer.byteLength,crc32:crc.toString(16).padStart(8,'0')}};return {manifest,buffer};}
const joker=synthetic(J),natural=synthetic(Natural),policy=new J.Strategy(joker.manifest,joker.buffer);assert.throws(()=>new Natural.Strategy(joker.manifest,joker.buffer));assert.throws(()=>new J.Strategy(natural.manifest,natural.buffer));
for(const f of data.fixtures){const p=policy.lookup(f.hand).policy;assert(Math.abs(p.reduce((a,b)=>a+b,0)-1)<1e-12);}
(async()=>{
 const messages=[],self={postMessage:x=>messages.push(x)},context={Taiwanese:Natural,importScripts:()=>{},self,setTimeout,console};vm.runInNewContext(workerSource,context);
 await self.onmessage({data:{type:'variant',jokers:true}});
 await self.onmessage({data:{type:'load',id:1,...joker}});assert(messages.some(m=>m.type==='ready'&&m.source.jokers));messages.length=0;
 const hand=J.parseHand('J1 J2 As Ah Kd Qh 2c');
 await self.onmessage({data:{type:'grade',id:2,hand,action:0,jokers:true,opponentCount:2,selection:16,holdout:32,seed:456}});
 const result=messages.find(m=>m.type==='graded');assert(result,JSON.stringify(messages.at(-1)));assert.equal(result.mode,'strategy');verifyAllSets(result,true);assert(result.reveal.boards.flat().every(c=>c<52));assert.equal(result.reveal.opponents.length,2);assert(Number.isFinite(result.margin));
 messages.length=0;await self.onmessage({data:{type:'variant',jokers:false}});await self.onmessage({data:{type:'status',id:3}});assert(messages.some(m=>m.type==='ready'&&m.mode==='demo'));
 await self.onmessage({data:{type:'load',id:4,...natural}});assert(messages.some(m=>m.type==='ready'&&m.id===4&&!m.source.jokers));
 messages.length=0;await self.onmessage({data:{type:'grade',id:5,hand,action:0,jokers:true,selection:16,holdout:32}});assert(messages.some(m=>m.type==='error'));
 console.log('Joker browser/native full matrices, ranking, orbit weights, exhaustive substitutions, two-opponent dealing, complete formats and variant switching passed.');
})().catch(e=>{console.error(e);process.exitCode=1});
