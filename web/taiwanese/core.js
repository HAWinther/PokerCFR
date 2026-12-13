/* Taiwanese natural-card model. Native encoding: suits shcd, ranks A23456789TJQK.
 * This differs from PokerLibrary/javascript's 2..A/shdc encoding. */
(function(root){
'use strict';
const ROWS=6009159, RECORD_BYTES=8, HEADER_BYTES=64, ACTIONS=[], RANKS='A23456789TJQK', SUITS='shcd';
for(let top=0;top<7;top++)for(let a=0;a<7;a++)for(let b=a+1;b<7;b++)if(a!==top&&b!==top)ACTIONS.push({top,middle:[a,b],bottom:Array.from({length:7},(_,i)=>i).filter(i=>i!==top&&i!==a&&i!==b)});
const actionMap=new Int16Array(7*128).fill(-1);ACTIONS.forEach((a,i)=>actionMap[a.top*128+(1<<a.middle[0])+(1<<a.middle[1])]=i);
const pop=new Uint8Array(8192);for(let i=1;i<8192;i++)pop[i]=pop[i>>1]+(i&1);
let counts=null;
const offset=(lower,slots,cards)=>(lower*5+slots)*8+cards;
function indexTable(){
 if(counts)return counts;const c=new Uint32Array(8193*5*8);for(let lower=0;lower<=8192;lower++)c[offset(lower,0,0)]=1;
 for(let lower=8191;lower>=0;lower--)for(let slots=1;slots<=4;slots++)for(let cards=0;cards<=7;cards++)c[offset(lower,slots,cards)]=c[offset(lower+1,slots,cards)]+(pop[lower]<=cards?c[offset(lower,slots-1,cards-pop[lower])]:0);
 if(c[offset(0,4,7)]!==ROWS)throw Error('Hand index initialization failed.');counts=c;return c;
}
function rankMasks(masks){
 const c=indexTable();let lower=0,remaining=7,slots=4,index=0;
 for(const m of masks){if(!Number.isInteger(m)||m<lower||m>8191)throw Error('Invalid suit masks.');index+=c[offset(lower,slots,remaining)]-c[offset(m,slots,remaining)];lower=m;remaining-=pop[m];slots--;if(remaining<0)throw Error('Invalid card count.');}
 if(slots!==0||remaining!==0)throw Error('Expected seven cards.');return index;
}
function unrank(index){
 if(!Number.isInteger(index)||index<0||index>=ROWS)throw Error('Invalid hand index.');const c=indexTable(),masks=[];let lower=0,remaining=7,slots=4;
 for(let s=0;s<4;s++){const base=c[offset(lower,slots,remaining)];let lo=lower,hi=8191;while(lo<hi){const mid=(lo+hi)>>1;if(index<base-c[offset(mid+1,slots,remaining)])hi=mid;else lo=mid+1;}masks.push(lo);index-=base-c[offset(lo,slots,remaining)];remaining-=pop[lo];lower=lo;slots--;}
 if(index||remaining)throw Error('Hand index decode failed.');return masks;
}
function validateHand(hand){if(!Array.isArray(hand)||hand.length!==7||new Set(hand).size!==7||hand.some(c=>!Number.isInteger(c)||c<0||c>=52))throw Error('Enter seven distinct natural cards.');}
function parseHand(text){const tokens=text.trim().split(/[\s,]+/);const hand=tokens.map(t=>{if(!/^[A2-9TJQK][shcd]$/i.test(t))throw Error('Use cards such as As Ah 2s 2h 3s 3h Kd.');return SUITS.indexOf(t[1].toLowerCase())*13+RANKS.indexOf(t[0].toUpperCase());});validateHand(hand);return hand;}
function cardText(card){return RANKS[card%13]+SUITS[Math.floor(card/13)];}
function canonicalise(hand){
 validateHand(hand);const masks=[0,0,0,0],position=Array.from({length:4},()=>Array(13).fill(-1));
 hand.forEach((c,i)=>{const s=Math.floor(c/13),r=c%13;masks[s]|=1<<r;position[s][r]=i;});
 const suits=[0,1,2,3].sort((a,b)=>masks[a]-masks[b]||a-b),sorted=suits.map(s=>masks[s]),toCanonical=[],toInput=[];
 for(const s of suits)for(let r=0;r<13;r++)if(position[s][r]>=0){toCanonical[position[s][r]]=toInput.length;toInput.push(position[s][r]);}
 return {masks:sorted,index:rankMasks(sorted),toCanonical,toInput};
}
function mappedAction(id,positions){const a=ACTIONS[id];const mapped=actionMap[positions[a.top]*128+(1<<positions[a.middle[0]])+(1<<positions[a.middle[1]])];if(mapped<0)throw Error('Invalid arrangement.');return mapped;}
function actionId(top,middle){if(!Number.isInteger(top)||top<0||top>6||middle.length!==2||middle[0]===middle[1]||middle.includes(top)||middle.some(i=>!Number.isInteger(i)||i<0||i>6))throw Error('Choose one top card and two middle cards.');const id=actionMap[top*128+(1<<middle[0])+(1<<middle[1])];if(id<0)throw Error('Invalid arrangement.');return id;}
function actionOrbits(masks){
 const parent=Array.from({length:105},(_,i)=>i);if(!masks.some((m,s)=>s<3&&m&&m===masks[s+1]))return parent;
 const cards=[],positions=Array.from({length:4},()=>Array(13).fill(-1));for(let s=0;s<4;s++)for(let r=0;r<13;r++)if(masks[s]&(1<<r)){positions[s][r]=cards.length;cards.push(s*13+r);}
 const find=a=>{while(parent[a]!==a){parent[a]=parent[parent[a]];a=parent[a];}return a;};
 for(let s=0;s<3;s++)if(masks[s]&&masks[s]===masks[s+1]){const permutation=cards.map(c=>{const suit=Math.floor(c/13);return positions[suit===s?s+1:suit===s+1?s:suit][c%13];});for(let a=0;a<105;a++){const x=find(a),y=find(mappedAction(a,permutation));if(x!==y)parent[Math.max(x,y)]=Math.min(x,y);}}
 return parent.map((_,a)=>find(a));
}
function decodeRecord(record,masks){
 if(record.length!==8)throw Error('Invalid strategy record.');const group=actionOrbits(masks),count=new Uint8Array(105),mass=new Float64Array(105);for(const a of group)count[a]++;
 let total=0;for(let i=0;i<4;i++){const a=record[2*i],w=record[2*i+1];if(!w){if(a!==255)throw Error('Invalid unused strategy entry.');continue;}if(a>=105||group[a]!==a||mass[a])throw Error('Invalid strategy arrangement.');mass[a]=w;total+=w;}
 if(!total||total>255)throw Error('Invalid strategy weights.');const policy=new Float64Array(105);for(let a=0;a<105;a++)policy[a]=mass[group[a]]/(total*count[group[a]]);return {policy,retainedMass:total/255,groups:group};
}
const crcTable=Uint32Array.from({length:256},(_,i)=>{let c=i;for(let k=0;k<8;k++)c=(c>>>1)^((c&1)?0xedb88320:0);return c>>>0;});
function crc32(bytes){let c=0xffffffff;for(let i=0;i<bytes.length;i++)c=crcTable[(c^bytes[i])&255]^(c>>>8);return (c^0xffffffff)>>>0;}
function readHeader(bytes){
 if(bytes.length<64||String.fromCharCode(...bytes.subarray(0,8))!=='TWTOP4v1')throw Error('Unsupported strategy format.');const d=new DataView(bytes.buffer,bytes.byteOffset,64),u=n=>d.getUint32(n,true);
 if(u(8)!==ROWS||u(12)!==105||u(16)!==8||u(40)!==2||u(44)!==8||bytes[48]!==1||bytes[49]!==2||bytes[50]!==3||bytes[51]!==1||bytes[52]!==1||bytes[53]!==1||bytes.subarray(54,60).some(x=>x)||u(60)!==crc32(bytes.subarray(0,60)))throw Error('Strategy rules/version/header checksum mismatch.');
 return {rows:u(8),crc:u(20),iterations:d.getBigUint64(24,true).toString(),digest:d.getBigUint64(32,true).toString()};
}
function validateManifest(m){
 if(!m||m.format!=='taiwanese-top4-v1'||m.status!=='experimental-trained-average'||m.rowCount!==ROWS||m.recordBytes!==8||m.actions!==105||m.indexVersion!=='suit-multiset-dp-v1'||m.actionVersion!=='top-middle-lex-v1'||m.cardEncoding!=='suit*13+rank;shcd;A23456789TJQK'||m.encoding!=='four-suit-orbits-original-mass-u8'||m.rules?.boards!==2||String(m.rules?.weights)!=='1,2,3'||m.rules?.scoop!==8||m.rules?.jokers!==false||m.source?.policy!=='average'||m.payload?.bytes!==64+ROWS*8||typeof m.payload?.crc32!=='string'||!/^[0-9a-f]{8}$/i.test(m.payload.crc32))throw Error('Incompatible strategy manifest.');
}
class Strategy {
 constructor(manifest,buffer,progress=()=>{}){
  validateManifest(manifest);const bytes=new Uint8Array(buffer);if(bytes.length!==manifest.payload.bytes)throw Error('Incomplete strategy download.');const header=readHeader(bytes);
  if(header.iterations!==String(manifest.source.iterations)||header.digest!==String(manifest.source.tableDigest)||header.crc!==parseInt(manifest.payload.crc32,16))throw Error('Manifest and strategy belong to different versions.');
  const data=bytes.subarray(64);if(crc32(data)!==header.crc)throw Error('Strategy checksum failed.');
  for(let row=0;row<ROWS;row++){const at=row*8;let sum=0;for(let i=0;i<4;i++){const a=data[at+i*2],w=data[at+i*2+1];if(!w){if(a!==255)throw Error('Invalid empty strategy entry.');}else{if(a>=105)throw Error('Invalid strategy action.');for(let j=0;j<i;j++)if(data[at+2*j+1]&&data[at+2*j]===a)throw Error('Duplicate strategy action.');sum+=w;}}if(!sum||sum>255)throw Error('Invalid strategy probability.');if(row%65536===0)progress(row/ROWS);}
  progress(1);this.data=data;this.manifest=manifest;this.header=header;
 }
 lookup(hand){const c=canonicalise(hand),record=this.data.subarray(c.index*8,c.index*8+8),decoded=decodeRecord(record,c.masks),physical=new Float64Array(105);for(let a=0;a<105;a++)physical[a]=decoded.policy[mappedAction(a,c.toCanonical)];const suggestions=[];for(let i=0;i<4;i++)if(record[2*i+1]){const rep=record[2*i];suggestions.push({action:mappedAction(rep,c.toInput),weight:record[2*i+1]/(decoded.retainedMass*255),equivalents:decoded.groups.filter(a=>a===rep).length});}return {policy:physical,retainedMass:decoded.retainedMass,suggestions,index:c.index};}
}
function rng(seed){let state=seed>>>0;return {next(){state=(state+0x6d2b79f5)>>>0;let t=state;t=Math.imul(t^(t>>>15),t|1);t^=t+Math.imul(t^(t>>>7),t|61);return (t^(t>>>14))>>>0;},integer(n){if(!Number.isInteger(n)||n<1||n>4294967296)throw Error('Invalid random bound.');const limit=Math.floor(4294967296/n)*n;let x;do{x=this.next();}while(x>=limit);return x%n;},uniform(){return this.next()/4294967296;}};}
function drawCards(excluded,count,random){const blocked=new Set(excluded),deck=Array.from({length:52},(_,i)=>i).filter(c=>!blocked.has(c));for(let i=0;i<count;i++){const j=i+random.integer(deck.length-i);[deck[i],deck[j]]=[deck[j],deck[i]];}return deck.slice(0,count);}
function randomHand(random){return drawCards([],7,random);}
function world(hero,random,opponentCount=1){validateHand(hero);if(!Number.isInteger(opponentCount)||opponentCount<1||opponentCount>2)throw Error('Choose one or two opponents.');const n=opponentCount*7,drawn=drawCards(hero,n+10,random),opponents=Array.from({length:opponentCount},(_,i)=>drawn.slice(i*7,i*7+7));return {hero:hero.slice(),opponent:opponents[0],opponents,boards:[drawn.slice(n,n+5),drawn.slice(n+5,n+10)]};}
// Independent five-card evaluator, adapted from PokerLibrary/javascript for native IDs.
function five(cards){
 const counts=new Uint8Array(15),ranks=cards.map(c=>c%13===0?14:c%13+1).sort((a,b)=>b-a);for(const r of ranks)counts[r]++;
 const flush=cards.every(c=>Math.floor(c/13)===Math.floor(cards[0]/13)),unique=[...new Set(ranks)];if(unique[0]===14)unique.push(1);let straight=0;for(let i=0;i<=unique.length-5;i++)if(unique[i]-unique[i+4]===4){straight=unique[i];break;}
 const groups=[];for(let r=14;r>=2;r--)if(counts[r])groups.push([counts[r],r]);groups.sort((a,b)=>b[0]-a[0]||b[1]-a[1]);const ordered=groups.map(g=>g[1]);let value;
 if(flush&&straight)value=[8,straight];else if(groups[0][0]===4)value=[7,...ordered];else if(groups[0][0]===3&&groups[1][0]===2)value=[6,...ordered];else if(flush)value=[5,...ranks];else if(straight)value=[4,straight];else if(groups[0][0]===3)value=[3,...ordered];else if(groups[0][0]===2&&groups[1][0]===2)value=[2,...ordered];else if(groups[0][0]===2)value=[1,...ordered];else value=[0,...ranks];while(value.length<6)value.push(0);return value.reduce((n,x)=>n*15+x,0);
}
const boardTriples=[];for(let i=0;i<5;i++)for(let j=i+1;j<5;j++)for(let k=j+1;k<5;k++)boardTriples.push([i,j,k]);
function parts(hand,board){
 const base=five(board),top=hand.map(c=>{let best=base;for(let omit=0;omit<5;omit++)best=Math.max(best,five([c,...board.filter((_,i)=>i!==omit)]));return best;}),middle=new Float64Array(128),omaha=new Float64Array(128);
 for(let a=0;a<7;a++)for(let b=a+1;b<7;b++){const mask=(1<<a)|(1<<b);let best=0;for(const t of boardTriples)best=Math.max(best,five([hand[a],hand[b],board[t[0]],board[t[1]],board[t[2]]]));omaha[mask]=best;middle[mask]=Math.max(top[a],top[b],best);}
 return ACTIONS.map(a=>{let bottom=0;for(let i=0;i<4;i++)for(let j=i+1;j<4;j++)bottom=Math.max(bottom,omaha[(1<<a.bottom[i])|(1<<a.bottom[j])]);return [top[a.top],middle[(1<<a.middle[0])|(1<<a.middle[1])],bottom];});
}
function evaluateWorld(w){const cards=[...w.hero,...w.opponent,...w.boards.flat()];if(cards.length!==24||new Set(cards).size!==24||cards.some(c=>!Number.isInteger(c)||c<0||c>51))throw Error('A deal must contain 24 distinct natural cards.');return w.boards.map(b=>[parts(w.hero,b),parts(w.opponent,b)]);}
function evaluateTable(w){const cards=[...w.hero,...w.opponents.flat(),...w.boards.flat()];if(w.hero.length!==7||w.boards.length!==2||w.boards.some(b=>b.length!==5)||w.opponents.length<1||w.opponents.length>2||w.opponents.some(h=>h.length!==7)||new Set(cards).size!==cards.length||cards.some(c=>!Number.isInteger(c)||c<0||c>51))throw Error('Invalid table deal.');const hero=w.boards.map(b=>parts(w.hero,b));return w.opponents.map(h=>w.boards.map((b,i)=>[hero[i],parts(h,b)]));}
function payoff(tables,a,b,details=false){let points=0,allWin=true,allLose=true;const rows=[];for(let board=0;board<2;board++){const signs=[];for(let row=0;row<3;row++){const sign=Math.sign(tables[board][0][a][row]-tables[board][1][b][row]);points+=(row+1)*sign;allWin&&=sign>0;allLose&&=sign<0;signs.push(sign);}rows.push(signs);}const scoop=allWin?8:allLose?-8:0;return details?{points:points+scoop,rows,scoop}:points+scoop;}
function samplePolicy(hand,strategy,random){if(!strategy)return random.integer(105);const p=strategy.lookup(hand).policy;let x=random.uniform();for(let a=0;a<105;a++){x-=p[a];if(x<0)return a;}return 104;}
function sampleAction(hand,strategy,random){if(!strategy)return random.integer(105);return samplePolicy(hand,strategy,random);}
const api={ROWS,RECORD_BYTES,HEADER_BYTES,ACTIONS,RANKS,SUITS,indexTable,rankMasks,unrank,parseHand,cardText,canonicalise,mappedAction,actionId,actionOrbits,decodeRecord,crc32,readHeader,validateManifest,Strategy,rng,randomHand,world,five,parts,evaluateWorld,evaluateTable,payoff,sampleAction};
if(typeof module!=='undefined')module.exports=api;root.Taiwanese=api;
})(typeof self!=='undefined'?self:globalThis);
