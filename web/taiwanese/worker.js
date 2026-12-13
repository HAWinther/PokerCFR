'use strict';
importScripts('core.js?v=3');
let T=Taiwanese,strategy=null,generation=0;
const send=(type,id,data={})=>self.postMessage({type,id,...data});
const pause=()=>new Promise(resolve=>setTimeout(resolve,0));
function current(token){if(token!==generation)throw Error('cancelled');}
async function grade(message,token){
 const {id,hand,action}=message;if(message.jokers!==undefined&&message.jokers!==T.jokers)throw Error('Card variant changed; deal a new hand.');T.canonicalise(hand);if(!Number.isInteger(action)||action<0||action>=105)throw Error('Invalid chosen arrangement.');
 const selection=Number(message.selection??128),holdout=Number(message.holdout??512),seed=Number(message.seed)>>>0;
 if(!Number.isInteger(selection)||selection<16||selection>5000||!Number.isInteger(holdout)||holdout<32||holdout>10000)throw Error('Invalid evaluation sample count.');
 const opponentCount=message.opponentCount??1;if(!Number.isInteger(opponentCount)||opponentCount<1||opponentCount>2)throw Error('Choose one or two opponents.');
 const dealWith=(random)=>{const world=T.world(hand,random,opponentCount);return {world,actions:world.opponents.map(h=>T.sampleAction(h,frozen,random)),tables:T.evaluateTable(world)};};
 const score=(deal,a)=>deal.tables.reduce((sum,t,i)=>sum+T.payoff(t,a,deal.actions[i]),0);
 const frozen=strategy,random=T.rng(seed^0x835a21c7),sum=new Float64Array(105);
 for(let i=0;i<selection;i++){
  current(token);const deal=dealWith(random);
  for(let a=0;a<105;a++)sum[a]+=score(deal,a);
  if(i%8===7){send('progress',id,{stage:'Finding a comparison',done:i+1,total:selection});await pause();}
 }
 let searchBest=0;for(let a=1;a<105;a++)if(sum[a]>sum[searchBest])searchBest=a;
 const fresh=T.rng(seed^0x692fb413),evMean=new Float64Array(105),evM2=new Float64Array(105),samples=new Float64Array(holdout*105),deltaMean=new Float64Array(105),deltaM2=new Float64Array(105);
 for(let i=0;i<holdout;i++){
  current(token);const deal=dealWith(fresh),values=Float64Array.from({length:105},(_,a)=>score(deal,a));
  samples.set(values,i*105);
  for(let a=0;a<105;a++){
   const d=values[a]-evMean[a];evMean[a]+=d/(i+1);evM2[a]+=d*(values[a]-evMean[a]);
  }
  if(i%8===7){send('progress',id,{stage:'Checking all sets on fresh deals',done:i+1,total:holdout});await pause();}
 }
 // Use exactly the same EV ordering as the table, including action-ID tie breaks.
 let best=0;for(let a=1;a<105;a++)if(evMean[a]>evMean[best])best=a;
 // Recompute paired error bars against the displayed winner from the cached deals.
 // These are descriptive pointwise errors; selecting the winner can bias its estimate.
 for(let i=0;i<holdout;i++){
  const at=i*105,reference=samples[at+best];
  for(let a=0;a<105;a++){
   const difference=samples[at+a]-reference,change=difference-deltaMean[a];deltaMean[a]+=change/(i+1);deltaM2[a]+=change*(difference-deltaMean[a]);
  }
  if(i%256===255){current(token);await pause();}
 }
 current(token);const revealRandom=T.rng(seed^0x14bbd9a5),deal=dealWith(revealRandom),opponents=deal.world.opponents.map((h,i)=>({hand:h,action:deal.actions[i],outcome:T.payoff(deal.tables[i],action,deal.actions[i],true)})),outcome={points:opponents.reduce((sum,o)=>sum+o.outcome.points,0)};
 const heroPolicy=frozen?frozen.lookup(hand):null,margin=value=>1.96*Math.sqrt(Math.max(0,value)/(holdout-1)/holdout);
 const allSets=Array.from({length:105},(_,a)=>({action:a,ev:evMean[a],margin:margin(evM2[a]),delta:evMean[a]-evMean[best],deltaMargin:margin(deltaM2[a]),frequency:heroPolicy?heroPolicy.policy[a]:null}));
 send('graded',id,{mode:frozen?'strategy':'demo',action,best,searchBest,chosenEV:evMean[action],comparisonEV:evMean[best],improvement:Math.max(0,evMean[best]-evMean[action]),margin:margin(deltaM2[action]),allSets,selection,holdout,opponentCount,reveal:{...deal.world,opponents,action:deal.actions[0],outcome},suggestions:heroPolicy?.suggestions??[],retainedMass:heroPolicy?.retainedMass??null});
}
self.onmessage=async event=>{
 const message=event.data||{},id=message.id;
 if(message.type==='cancel'){generation++;return;}
 if(message.type==='variant'){generation++;try{T=Taiwanese.createVariant(message.jokers);strategy=null;send('variant-ready',id,{jokers:T.jokers});}catch(error){send('error',id,{message:error.message});}return;}
 if(message.type==='status'){send('ready',id,{mode:strategy?'strategy':'demo',source:strategy?.header??null});return;}
 const token=++generation;
 try{
  if(message.type==='load'){
   if(message.manifest?.rules?.jokers!==T.jokers)throw Error('Select the matching card variant before loading this strategy.');
   const loaded=new T.Strategy(message.manifest,message.buffer,value=>send('load-progress',id,{value}));current(token);strategy=loaded;
   send('ready',id,{mode:'strategy',source:loaded.header,diagnostics:loaded.manifest.diagnostics});return;
  }
  if(message.type==='grade'){await grade(message,token);return;}
  throw Error('Unknown trainer operation.');
 }catch(error){if(error.message!=='cancelled'&&token===generation)send('error',id,{message:error.message});}
};
