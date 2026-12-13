'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm');
const core=require(process.argv[2]),source=fs.readFileSync(process.argv[3],'utf8'),draws=[],messages=[];
const base=a=>a===7?10:-a/20,scale=a=>1+a%3;
const T={jokers:false,rng:core.rng,canonicalise:()=>({}),world:(hero,r,opponentCount)=>{const z=r.integer(2)?1:-1;draws.push(z);return {hero,opponent:hero,opponents:Array(opponentCount).fill(hero),boards:[[0,1,2,3,4],[5,6,7,8,9]],z};},sampleAction:()=>0,evaluateTable:w=>w.opponents.map(()=>w.z),payoff:(z,a,b,details)=>{const points=base(a)+scale(a)*z;return details?{points,rows:[[0,0,0],[0,0,0]],scoop:0}:points;}};
const self={postMessage:m=>messages.push(m)};vm.runInNewContext(source,{Taiwanese:T,self,importScripts:()=>{},setTimeout,console});
(async()=>{
 await self.onmessage({data:{type:'grade',id:1,hand:[0,1,2,3,4,5,6],action:3,selection:16,holdout:32,seed:456}});
 const result=messages.find(m=>m.type==='graded');assert(result,JSON.stringify(messages));assert.equal(result.best,7);assert.equal(result.allSets.length,105);
 const held=draws.slice(16,48),average=held.reduce((a,b)=>a+b,0)/32,variance=held.reduce((sum,z)=>sum+(z-average)**2,0)/31,se=Math.sqrt(variance/32);
 const close=(a,b)=>assert(Math.abs(a-b)<1e-11,`${a} vs ${b}`);
 for(const s of result.allSets){close(s.ev,base(s.action)+scale(s.action)*average);close(s.margin,1.96*scale(s.action)*se);close(s.delta,base(s.action)-base(7)+(scale(s.action)-scale(7))*average);close(s.deltaMargin,1.96*Math.abs(scale(s.action)-scale(7))*se);assert.equal(s.frequency,null);}
 close(result.chosenEV,result.allSets[3].ev);close(result.comparisonEV,result.allSets[7].ev);close(result.improvement,-result.allSets[3].delta);close(result.margin,result.allSets[3].deltaMargin);
 // Reproduce the reported failure: initial search prefers 7, but the displayed
 // sample makes the user's set 3 best (tied with 4). Display must pick row #1.
 for(const action of [3,0]){
  draws.length=0;messages.length=0;
  T.payoff=(z,a,b,details)=>{const winner=draws.length<=16?a===7:(a===3||a===4),points=winner?10:0;return details?{points,rows:[[0,0,0],[0,0,0]],scoop:0}:points;};
  await self.onmessage({data:{type:'grade',id:2,hand:[0,1,2,3,4,5,6],action,selection:16,holdout:32,seed:456}});
  const changed=messages.find(m=>m.type==='graded');assert(changed,JSON.stringify(messages));assert.equal(changed.searchBest,7);assert.equal(changed.best,3);
  const ranked=changed.allSets.slice().sort((a,b)=>b.ev-a.ev||a.action-b.action);assert.equal(ranked[0].action,changed.best);assert.equal(changed.comparisonEV,10);assert(changed.comparisonEV>=changed.chosenEV);assert.equal(changed.improvement,action===3?0:10);
  for(const set of changed.allSets){assert(set.delta<=0);assert.equal(set.delta,set.ev-changed.comparisonEV);assert.equal(set.deltaMargin,0);}
 }
 console.log('All-set moments, changed search winner, chosen-set dominance and deterministic ranking ties passed.');
})().catch(e=>{console.error(e);process.exitCode=1;});
