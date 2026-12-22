import {isPublic} from './spaces.js'
import {placeMesh} from './space-mesh.js'
import {loft,rectangle,extrude} from './primitives.js'
import {InstanceMesh,batchStats} from './instancing.js'
import {Mesh,add,mul,sub,random,dot,point3} from './geometry.js'
import {offset,footprint,overlaps} from './layout.js'
import {resolveMetro,resolveLayout,frame,facing,signed,near} from './metro.js'
import {kit,ring,gridLights,pi,ink,tar,iron,alloy,dust,bone,red,gold,teal,blue,white,hot,cyan,pink,amber,glass,clay,accents} from './metro-kit.js'
import {infrastructure} from './metro-transit.js'
import {metroBuildHalfSize} from './metro-bounds.js'

function excludeRoute(m,{r,fragments}) {
  for(let i=1;i<fragments.length;i++){
    const a=fragments[i-1],z=fragments[i]
    m.groups[m.clip].zones.push([r.rail?7:8,...a.p,a.y,...z.p,z.y,r.radius])
  }
}
function conduit(m,b,cut) {
  const {r,fragments}=cut,w=r.radius
  m.clip=m.group()
  for(const other of b.cuts)if(other!==cut)excludeRoute(m,other)
  m.groups[m.clip].zones.push([b.o.type==='drum'?10:9,...b.p,b.a,b.w/2,b.d/2,b.low,b.high])
  const v=(q,x,h)=>point3(offset(q,0,x),q.y+h)
  for(let i=1;i<fragments.length;i++){
    const a=fragments[i-1],z=fragments[i]
    const band=(x,h,y,t,c,mat)=>m.quad(v(a,x,h),v(z,x,h),v(z,y,t),v(a,y,t),c,mat)
    band(-w,r.head,w,r.head,tar,4)
    band(-w,-1.4,w,-1.4,iron,4)
    for(const k of [-1,1]){
      band(k*w,-1.4,k*w,r.head,iron,4)
      band(k*w*.998,1,k*w*.998,1.33,red)
      band(k*(w-.38),r.head-.015,k*(w-.53),r.head-.015,i%3?white:tar,11)
    }
  }
  m.clip=0
}
function openings(m,b) {
  for(const cut of b.cuts)conduit(m,b,cut)
  for(const p of b.portals){
    const {box,lamp,text}=kit(m,p),w=p.half,y=p.y+p.r.head
    if(y+.9>b.high||y<b.low||signed(b,offset(p,w,-.2))>.75||signed(b,offset(p,-w,-.2))>.75)continue
    const col=p.r.rail?red:gold
    for(const k of [-1,1]){
      const x=k*(w+.28)
      const bottom=Math.max(b.low,p.y-1.48)
      box(x,(y+bottom+.85)/2,.28,.56,y-bottom+.85,1.25,iron,3)
      box(x,(y+bottom+.68)/2,.96,.42,y-bottom+.68,.21,col,3)
      for(let h=y-.6;h>bottom;h-=.89)box(x,h,1.08,.42,.21,.08,ink)
      const length=Math.min(4,y-bottom)
      box(x-k*.23,y-length/2,.99,.067,length,.1,cyan,11)
      lamp(x,y-1,1.41,amber,5)
    }
    box(0,y+.44,.41,w*2+1.58,.88,1.28,ink,3)
    box(0,y+.05,1.08,2*w+1.36,.13,.1,amber,11)
    box(0,y+.89,.64,2*w+1.68,.22,1.37,col,3)
    text(0,y+.48,1.065,3.27,.63,32+p.r.id%16,white)
  }
}

function arcade(m,f,w,y,col) {
  const {pos,box}=kit(m,f)
  const count=Math.ceil(w/2.7),l=w/count
  const arc=(i,x,r)=>pos(x,y+.07-Math.sin(pi*i/14)*r,.88-r*Math.cos(pi*i/14))
  for(let i=0;i<14;i++){
    for(let j=0;j<=count;j++) {
      const x=-w/2+l*j
      m.tube(arc(i,x,.99),arc(i+1,x,.99),.056,.056,bone,4)
    }
    for(let j=0;j<count;j++){
      const x=-w/2+l*j
      for(let t=0;t<5;t++){
        const a=x+t*l/5,b=a+l*.184
        m.quad(arc(i,a,.94),arc(i+1,a,.94),arc(i+1,b,.94),arc(i,b,.94),[tar,col,pink,cyan,ink][t],t===0||t===4?3:11)
      }
    }
  }
  box(0,y+.1,.93,w+.17,.21,2.22,iron,3)
}
function onSidewalk(r,p){
  const q=near(r,p)
  return q.y<.2&&q.d>r.width/2+1.01&&!r.crossings.some(c=>Math.abs(c.s-q.s)<c.gap+1.34)
}
function pedestrian(m,d,p,dir,seed) {
  const f=frame(p,dir),t=kit(m,f),y=.278
  const col=[red,clay,gold,teal,blue,iron,bone][seed%7],skin=seed%2?dust:clay
  const step=.07+random(seed)*.21
  const node=(x,h,z)=>[x,h+y,z]
  for(let k of [-1,1]){
    const foot=node(k*step,.09,k*.113),knee=node(.089+k*step*.4,.47,k*.109)
    t.beam(foot,knee,.064,tar,6,.084)
    t.beam(knee,node(0,.85,k*.096),.081,iron,6,.105)
    t.box(k*step+.034,y+.062,k*.113,.239,.12,.128,ink)
    const elbow=node(-.028-k*step*.47,1.079,k*.224)
    t.beam(node(0,1.356,k*.18),elbow,.093,col,6,.072)
    t.beam(elbow,node(.09-k*step*.58,.83,k*.245),.071,col,6,.054)
    t.beam(node(.09-k*step*.58,.845,k*.245),node(.1-k*step*.57,.756,k*.245),.052,skin)
  }
  t.beam(node(0,.79,0),node(0,1.39,0),.177,col,8,.223)
  t.beam(node(0,1.39,0),node(.021,1.48,0),.208,col,8,.112)
  t.beam(node(.034,1.456,0),node(.03,1.69,0),.093,skin,8,.128)
  t.beam(node(.014,1.61,0),node(.008,1.741,0),.15,tar,8,.114)
  t.box(.14,y+1.62,0,.035,.041,.175,ink)
  if(seed%3)t.box(-.21,y+1.17,0,.22,.454,.337,tar,4)
  d.note('pedestrian',p,1.2,f.out)
}
function retail(m,d,b,f,w,seed,col) {
  const {box,beam,text,sign,lamp}=kit(m,f)
  const y=b.low,n=Math.max(1,Math.floor(w/5.6)),l=(w-.68)/n
  const market=b.o.type==='arcade'
  box(0,y+.17,.58,w,.33,1.16,dust,2)
  for(let i=0;i<n;i++){
    const x=l*(i+.5-n/2),id=(seed+3*i)%8,c=accents[id]
    box(x,y+1.8,.11,l-.35,3,.24,glass,6)
    box(x,y+1.56,.28,1.28,2.53,.09,ink,3)
    box(x,y+1.72,.35,1.12,2.16,.06,glass,12)
    box(x+.39,y+1.38,.43,.043,.57,.07,bone,3)
    box(x,y+2.94,.39,1.17,.069,.12,amber,11)
    for(let k=0;k<3;k++){
      box(x+l*.32,y+1.06+k*.69,.34,l*.27,.06,.19,tar)
      for(let t=0;t<5;t++)box(x+l*(.221+.047*t),y+1.22+k*.69,.335,l*.034,.23,.087,[red,amber,teal,bone,blue][(t+i+k)%5],3)
    }
    for(let j=-2;j<=2;j++)box(x+j*l*.23,y+1.79,.26,.081,2.9,.092,tar,3)
    box(x-l/2,y+2.51,.29,.32,5,.65,iron,4)
    box(x,y+3.86,.3,l-.14,1.1,.61,ink,3)
    text(x,y+3.86,.625,l-.33,.94,market&&i===0?9:(seed+7*i)%32,c)
    box(x,y+3.18,.87,l-.14,.105,1.74,c,11)
    lamp(x,y+2.88,1.7,c,6.2)
    box(x-l*.39,y+1.57,.46,l*.22,2.41,.39,tar)
    sign(x-l*.39,y+1.57,.67,l*.21,2.31,id)
    const p=offset(f,x-.51,2.13)
    const route=d.routes.find(r=>!r.rail&&near(r,p).d<r.width/2+3.3)
    if(route&&onSidewalk(route,p)&&random(seed+9,i)>.24&&!d.blocks.some(t=>t!==b&&signed(t,p)<.56)){
      pedestrian(m,d,p,mul(f.dir,i%2?1:-1),seed+i)
    }
    if(market||random(seed,i)>.53){
      box(x+l*.24,y+.83,.82,1.95,1.08,.99,clay,4)
      box(x+l*.24,y+1.39,.82,2.1,.12,1.12,dust,3)
      for(let j=0;j<7;j++)box(x+l*.24+j*.215-.65,y+1.55,1,.17,.27,.18,[red,bone,teal][j%3],3)
      for(const k of [-1,1])beam([x+l*.24+k*.9,y+1,.74],[x+l*.24+k*.9,y+3.15,.74],.048,tar)
    }
  }
  if(market||b.o.type==='flats'&&seed%2)arcade(m,f,w,y+5.36,col)
  else {
    box(0,y+4.84,.72,w+.25,.55,1.49,iron,3)
    for(let k=0;k<2;k++)box(0,y+4.68+k*.29,1.48,w+.27,.057,.08,col,11)
  }
  d.note('frontage',f.p,y+2.6,f.out)
}
function escape(m,f,x,y,l,flights) {
  const {box,beam}=kit(m,f)
  for(let j=0;j<=flights;j++){
    const h=y+j*3.5,k=j%2?1:-1
    box(x,h,.91,l,.14,1.85,iron,3)
    box(x,h+.98,1.81,l,.069,.08,tar)
    for(let i=0;i<=14;i++)box(x+l*(i/14-.5),h+.48,1.81,.04,.98,.04,tar)
    for(let a of [-1,1]){
      beam([x+l*.49*a,h-1.17,.04],[x+l*.49*a,h,1.67],.079,iron)
      box(x+l*.49*a,h+.98,.96,.09,.069,1.71,iron)
    }
    if(j===flights)break
    const p=(t,z,u)=>[x+k*l*.42*(2*t-1),h+3.5*t+u,z]
    for(let i=0;i<14;i++)box(...p(i/14,.93,.1),l*.071,.1,.85,alloy)
    for(const z of [.5,1.36]){
      beam(p(0,z,0),p(1,z,0),.071,tar)
      beam(p(0,z,.9),p(1,z,.9),.043,iron)
    }
  }
}
function facade(m,d,b,f,w,side,quick) {
  const o=b.o,seed=o.seed+side*17,col=accents[seed%8],level=b.low+5.4,n=o.floors
  const {box,panel,beam,lamp,sign,text}=kit(m,f)
  const housing=o.type==='flats',tower=o.type==='office',hotel=o.type==='club',industrial=o.type==='works'
  const front=!side||d.routes.some(r=>{const q=near(r,f.p);return !r.rail&&q.d<r.radius+9&&dot(sub(q.p,f.p),f.out)>0})
  const neighbors=d.blocks.filter(t=>t!==b&&signed(t,f.p)<w*.5+3)
  function occupied(x,y,width,height) {
    for(const p of b.portals){
      if(dot(f.out,p.out)<.98||y+height/2<p.y-1.7||y-height/2>p.y+p.r.head+1.1)continue
      if(Math.abs(dot(sub(p.p,f.p),f.dir)-x)<p.half+width/2+.74)return true
    }
    for(const l of b.links){
      const delta=sub(l.door,f.p)
      if(Math.abs(dot(delta,f.out))>.03||Math.abs(y-l.y-1.4)>height/2+1.7)continue
      if(Math.abs(dot(delta,f.dir)-x)<width/2+1.6)return true
    }
    if(!neighbors.length)return false
    const space=footprint(offset(f,x,1),f.dir,width,2.1,y-height/2,y+height/2)
    return neighbors.some(t=>overlaps(t.box,space))
  }
  const bays=Math.max(2,Math.floor(w/3.3)),pitch=(w-.84)/bays
  if(front&&!b.low&&!quick&&!occupied(0,2.5,w-.18,5))retail(m,d,b,f,w,seed,col)
  else {
    box(0,level-2.68,.09,w-.6,4.35,.21,industrial?iron:glass,industrial?4:6)
    box(0,level-.31,.18,w,.23,.41,col,11)
  }
  for(let j=0;j<n;j++){
    const y=level+1.75+j*3.5
    box(0,y,.06,w-.78,housing?1.96:2.89,.15,glass,6)
    if(!housing||front){
      box(0,y-1.61,.21,w,.25,hotel?1.44:.5,hotel?bone:iron,3)
      if(hotel||tower&&j%5===0)box(0,y-1.57,hotel?.96:.48,w,.083,.08,hotel?cyan:hot,11)
    }
    if(!quick&&(housing||industrial))for(let i=0;i<bays;i++){
      const x=(i+.5-bays/2)*pitch
      if(random(seed+i,j)>.007*o.detail||occupied(x,y-1.28,1.48,.75))continue
      box(x,y-1.29,.42,1.34,.69,.86,dust,3)
      panel(x-.28,y-1.29,.864,.62,.61,alloy,7)
      for(let t=0;t<4;t++)box(x+.33,y-1.48+.12*t,.86,.49,.052,.074,tar)
      d.note('cooling',offset(f,x,.32),y-1.28,f.out)
    }
  }
  for(let i=0;i<=bays;i++){
    const x=(i-bays/2)*pitch
    box(x,level+n*1.75,.19,tower?.39:.24,n*3.5,.45,tower?alloy:iron,4)
    if((housing||industrial)&&i%3===0){
      for(let k=0;k<2;k++)beam([x+.14*k,level,.51],[x+.14*k,b.high+.3,.51],.062,k?red:alloy)
    }
  }
  if(tower||industrial||o.type==='stack') {
    for(let j=0;j+3<=n;j+=4) {
      if(tower&&(side+seed)%3)continue
      const h=level+j*3.5
      for(const k of [-1,1])beam([k*w*.47,h,.56],[-k*w*.47,Math.min(b.high,h+14),.56],.24,industrial?clay:alloy,5)
    }
    if(tower){
      for(let k of [-1,1]){
        const x=k*w*.416
        box(x,level+1.75*n,.53,1.86,n*3.5,1.5,seed%3?iron:dust,4)
        for(let j=-1;j<=1;j++)box(x+j*.49,level+1.75*n,1.31,.127,n*3.5,.09,j===1?col:tar,j===1?11:3)
      }
      for(let j=3;j<n;j+=6){
        box(0,level+3.5*j,.78,w,1.24,1.79,tar,4)
        for(let k=-1;k<=1;k++)box(0,level+3.5*j+.38*k,1.71,w,.11,.14,k===0?hot:alloy,k===0?11:3)
      }
    }
    for(let k=0;k<3;k++)box(-w*.43+k*.28,level+1.75*n,.63,.165,3.5*n,.31,k===1?tar:red,3)
  }
  if(!front)return
  if(housing&&w>14&&o.detail>30){
    const x=-w*.461
    for(let j=0;j<n-1;j+=4){
      const y=level+6.6+j*3.5
      if(j+4>n||occupied(x,y,1.16,12))continue
      box(x,y,.76,1.42,12.68,1.36,ink,3)
      for(let t=0;t<6;t++){
        const i=[19,22,27][(t+seed)%3],u=i%4*256+91,v=Math.floor(i/4)*80
        panel(x,y-4.91+t*1.96,1.47,1.33,1.54,col,14,[[u,v+79],[u+74,v+79],[u+74,v],[u,v]])
      }
      for(let k of [-1,1])box(x+k*.76,y,1.41,.079,12.89,.14,col,11)
    }
  }
  if(housing&&!quick&&w>=12&&o.detail>32){
    const x=w*.3
    let j=0
    while(j<n-1){
      if(occupied(x,level+3.5*(j+.5),5,5.3)){j++;continue}
      const start=j
      while(j<n-1&&!occupied(x,level+3.5*(j+.5),5,5.3))j++
      escape(m,f,x,level+start*3.5,4.62,j-start)
      d.note('fire',offset(f,x,1),level+start*3.5+1,f.out)
    }
  }
  if(hotel){
    box(0,b.high+1.31,.25,w*.85,3.1,.72,tar,3)
    text(0,b.high+1.3,.63,w*.82,3,4,pink)
    for(let j=-2;j<=2;j++)beam([j*w*.18,b.high,-2],[j*w*.18,b.high+2.7,.1],.08,iron)
  }
  const width=Math.min(w*(tower?.49:.265),n*1.72)
  const x=tower?.1*w:-w*.29
  if(o.detail>=20&&width>1.5)for(let j=n;j>=1;j--){
    const h=Math.min(3.5*j-.4,width*2.14),y=level+j*3.5-h*.5-.25
    if(occupied(x,y,width,h))continue
    const depth=tower?2.07:1.23
    box(x,y,depth*.5,width+.49,h+.51,depth,ink,3)
    sign(x,y,depth+.043,width,h,seed%8)
    for(let k of [-1,1])box(x+k*(width*.5+.19),y,depth+.055,.079,h+.52,.12,col,11)
    lamp(x,y,2,col,12)
    d.note('bannerAd',offset(f,x,1),y,f.out)
    break
  }
  if(!quick&&!occupied(-w*.43,8,1.9,5)&&o.detail>52) {
    const t=kit(m,facing(offset(f,-w*.43,1.35),f.dir))
    for(let j of [6.1,9.67])box(-w*.43,b.low+j,1.05,.12,.14,2.12,iron)
    t.box(0,b.low+7.9,0,1.71,3.44,.24,ink)
    t.sign(0,b.low+7.9,.135,1.64,3.35,(seed+2)%8)
    kit(m,facing(offset(f,-w*.43,1.35),mul(f.dir,-1))).sign(0,b.low+7.9,.135,1.64,3.35,(seed+2)%8)
  }
}
function roof(m,d,b,quick) {
  const {box,beam}=kit(m,b),y=b.high,w=b.w,h=b.d,seed=b.o.seed
  const plant=b.o.type==='works',tower=b.o.type==='office'
  extrude(m,rectangle(b,w+.79,h+.79,.36),y-.09,.46,iron,4,.081)
  for(const k of [-1,1]){
    box(0,y+.48,k*(h*.5-.1),w,.41,.24,dust)
    box(k*(w*.5-.1),y+.48,0,.24,.41,h,dust)
  }
  if(tower||plant){
    box(0,y+1.48,0,w*.76,2.48,h*.69,tar,4)
    for(let j=0;j<4;j++)box(0,y+.7+j*.64,0,w*.82,.28,h*.73,j===2?red:alloy,3)
  }
  const start=y+(tower||plant?2.77:.37)
  if(!quick&&w>14&&h>11){
    const sign=seed%2?1:-1
    const x=-w*.27*sign,z=.234*h
    box(x,start+1.44,z,5.15,3,3.07,seed%3?dust:teal,4)
    box(x,start+3,z,5.42,.24,3.39,tar)
    for(const k of [-1,1]) {
      const u=k*.28*w
      for(let i=0;i<5;i++)box(u,start+.97,-h*.23+i*.41,3.24,.09, .38,glass,12,.16)
      beam([u,start,-h*.21],[u,start+1,-h*.21],.079,tar)
    }
    for(let i=0;i<3;i++){
      const t=.23*i
      beam([x+t,start+3,z],[x+t,start+5,z],.083,iron)
      beam([x+t,start+5,z],[x+t+1.2,start+5,z],.084,iron)
    }
  }
  for(let i=0;i<Math.floor(w/4.25);i++){
    const x=-.33*w+3.2*i
    if(plant){
      const height=3.5+random(seed,i)*8
      beam([x,start,0],[x,start+height,0],1.45,dust,15,1.28)
      for(let j=0;j<4;j++)beam([x,start+height-j*.69,0],[x,start+height-j*.69+.31,0],1.39,red,15)
    }else{
      box(x,start+.69,0,2.86,1.39,h*.29,alloy,4)
      if(!quick)for(let j=0;j<7;j++)box(x,start+.25+j*.15,h*.146,2.62,.081,.09,iron)
      beam([x,start+1.4,0],[x,start+1.8,0],1,ink,9)
    }
  }
  const a=1.9+random(seed)*8
  for(let k=0;k<3;k++){
    const x=w*.27+k*.35,z=-h*.25
    beam([x,start,z],[x,start+a/(k+1),z],.084,alloy)
    box(x,start+a/(k+1),z,.18,.22,.18,hot,11)
  }
  d.note('crownCity',b.p,y+1)
}
function drum(m,d,b){
  const {beam}=kit(m,b),r=b.w/2,y=b.low,h=b.high-y
  beam([0,y,0],[0,b.high,0],r,iron,36)
  ring(m,b,r+.04,y,h,glass,10)
  for(let j=0;j<h-4;j+=7.5){
    const i=(Math.floor(j/7.5)+b.o.seed)%8
    ring(m,b,r+.35,y+j+1,3.49,white,13,36,i)
    for(let k of [.72,4.54]){
      beam([0,y+j+k,0],[0,y+j+k+.21,0],r+.51,ink,36)
      ring(m,b,r+.55,y+j+k,.11,accents[i],11)
    }
  }
  for(let i=0;i<3;i++){
    beam([0,b.high+i*.71,0],[0,b.high+i*.71+.42,0],r+.36+i*.4,iron,36)
    ring(m,b,r+.41+i*.4,b.high+i*.71,.23,hot,11)
  }
  beam([0,b.high,0],[0,b.high+2.01,0],r-.14,glass,36)
  beam([0,b.high+2,0],[0,b.high+4.02,0],r*.47,iron,16)
  beam([0,b.high+4,0],[0,b.high+9,0],.22,iron,7,.08)
  d.note('drumAd',offset(b,0,r+.48),y+h*.5,b.out)
}
function block(m,d,b,opt) {
  const {box}=kit(m,b),{o,w,low,high}=b,h=b.d
  m.ghost=o.id===opt.preview
  m.clip=m.group()
  for(const cut of b.cuts)excludeRoute(m,cut)
  if(opt.quick&&o.type!=='drum'){
    box(0,(low+high)/2,0,w,high-low,h,glass,10)
    box(0,high+.16,0,w+.42,.36,h+.42,alloy,3)
    box(0,low+4.64,0,w+.24,.31,h+.24,accents[o.seed%8],11)
    for(let j=2;j<o.floors;j+=3)box(0,low+5.4+j*3.5,0,w+.46,.41,h+.46,iron,3)
  }
  else if(o.type==='drum')drum(m,d,b)
  else {
    const color=o.type==='flats'?[teal,dust,clay,alloy][o.seed%4]:o.type==='club'?bone:o.type==='works'?clay:iron
    box(0,(low+high)/2,0,w,high-low,h,color,4)
    for(const [i,v] of [b.out,b.dir,mul(b.out,-1),mul(b.dir,-1)].entries()){
      const p=add(b.p,mul(v,(i%2?w:h)*.5))
      if(d.blocks.some(t=>t!==b&&signed(t,p)<-.5&&t.high>high))continue
      facade(m,d,b,facing(p,v),i%2?h:w,i,opt.quick)
    }
    roof(m,d,b,opt.quick)
  }
  if(low>0) {
    for(let k of [-1,1]) {
      box(0,low-.51,k*h*.36,w,.99,1.36,iron,4)
      box(0,low-.94,k*h*.36,w,.12,1.47,red,3)
    }
    for(const [index,p] of b.feet.entries()){
      m.tube(point3(p,low-.47),point3(b.p,low-.47),.74,.64,iron,6)
      const t=kit(m,frame(p,b.dir))
      t.box(0,low/2,0,1.37,low,1.34,dust,4)
      t.box(0,.88,0,1.62,1.76,1.61,tar)
      t.box(0,1.53,0,1.64,.26,1.63,gold)
      if(index===0&&low>4.3){
        t.box(0,low/2,0,1.79,low,1.76,glass,6)
        for(let k of [-1,1])t.box(k*.83,low/2,.92,.065,low,.088,cyan,11)
        t.box(0,1.47,.92,1.28,2.81,.17,alloy,3)
        t.box(0,1.47,1.01,.08,2.82,.02,iron)
        t.text(0,3.22,.94,1.66,.59,17,white)
        t.lamp(0,3.27,1.35,cyan,6)
      }
      t.box(0,low-1,0,2.32,1.49,2.24,alloy,4)
    }
  }
  m.clip=0
  openings(m,b)
  if(opt.selected===o.id||m.ghost){
    for(let k of [-1,1])for(let j of [-1,1]){
      box(k*w/2,(low+high)/2,j*h/2,.26,high-low,.26,cyan,11)
      box(k*w*.5,high+.84,0,.26,.28,h,cyan,11)
      box(0,high+.84,j*h*.5,w,.28,.26,cyan,11)
    }
  }
  m.ghost=false
}
function skyline(m) {
  for(let j=0;j<4;j++){
    const a=j*pi/2,f=frame([0,0],[Math.cos(a),Math.sin(a)]),{box,beam}=kit(m,f)
    for(let i=-12;i<=12;i++){
      const h=24+random(j,i)*97,x=i*20,z=metroBuildHalfSize+20+random(i,j)*24
      box(x,h/2,z,17,h,19,glass,10)
      box(x,h+3,z,14,6,14,iron,4)
      box(x-7,h*.68,z-9.55,.29,h*.61,.28,random(i,j)>.56?hot:cyan,11)
      box(x,h+7,z,.33,5,.35,alloy)
    }
  }
}
function packet(m,events,center,radius,owners,key){
  return {...m.finish(),events,center,radius,owners,key,records:m.records}
}

function pack(batches){
  const base=new Mesh(6)
  const edge=metroBuildHalfSize+100
  base.quad([-edge,0,-edge],[-edge,0,edge],[edge,0,edge],[edge,0,-edge],iron,2)
  const occupied=batches.filter(b=>b.groupOffset).sort((a,b)=>a.groupOffset-b.groupOffset)
  const free=[]
  let high=1
  for(const b of occupied){
    if(b.groupOffset>high)free.push({start:high,end:b.groupOffset})
    high=b.groupOffset+b.groups.length
  }
  for(const b of batches){
    if(!b.groupOffset){
      const hole=free.find(r=>r.end-r.start>=b.groups.length)
      b.groupOffset=hole?.start??high
      if(hole)hole.start+=b.groups.length
      else high+=b.groups.length
    }
    for(const [i,g] of b.groups.entries())base.groups[b.groupOffset+i]=g
  }
  for(let i=1;i<high;i++)base.groups[i]??=base.groups[0]
  return base.buffers()
}

function neighbors(d){
  const index=new Map()
  for(const r of d.routes){
    const adjacent=d.blocks.filter(b=>near(r,b.p).d<r.radius+Math.hypot(b.w,b.d)*.5+9)
    const piers=d.piers.filter(q=>q.r===r).map(q=>[q.p,q.y])
    const blockers=d.routes.filter(t=>t!==r&&t.points.some((p,i)=>i%12===0&&near(r,p).d<r.radius+t.radius+13)).map(t=>[t.o,t.lifts])
    index.set(r.id,{adjacent,piers,blockers})
  }
  for(const b of d.blocks){
    const reach=Math.hypot(b.w,b.d)/2
    const others=d.blocks.filter(t=>t!==b&&signed(t,b.p)<reach+5)
    const routes=d.routes.filter(r=>near(r,b.p).d<reach+r.radius+12)
    index.set(b.o.id,{others,routes})
  }
  return index
}

export function metroBuilder(){
  let cache=new Map(),geometry,lightKey,lights,layout,layoutKey,dependencies,solved,solveKey
  return function build(scene,opt={}){
    const start=performance.now()
    const topology=scene.filter(o=>!isPublic(o))
    const layoutId=JSON.stringify(topology.map(o=>o.points?o:[o.id,o.type,o.x,o.z,o.w,o.d,o.y,o.floors,o.rotation]))
    if(layoutKey!==layoutId){
      layout=resolveLayout(topology)
      layoutKey=layoutId
      dependencies=neighbors(layout)
    }
    const signature=JSON.stringify([scene,opt.preview])
    if(signature!==solveKey){
      solved=resolveMetro(scene,layout,opt.preview)
      solveKey=signature
    }
    const d=solved
    const next=new Map(),batches=[],rebuilt=[]
    const details=[],events=d.events.slice()
    const alignment=r=>r.ends?.map(e=>[e.host.id,e.host.width,e.p,e.dir,e.y,e.s])
    const routeState=r=>[r.o,r.lifts,r.holes,r.crossings,r.merges,r.trim,alignment(r)]
    function part(key,input,owners,center,radius,emit){
      const signature=JSON.stringify(input)
      let item=cache.get(key)
      if(!item||item.signature!==signature||(item.draft&&!opt.quick)){
        const m=new InstanceMesh(),notes=[]
        m.records=[]
        const local={...d,note:(rule,p,y,look)=>notes.push({rule,p,y,look,source:key})}
        emit(m,local)
        item={signature,draft:!!opt.quick,batch:packet(m,notes,center,radius,owners,key)}
        rebuilt.push(key)
      }
      next.set(key,item)
      batches.push(item.batch)
      events.push(...item.batch.events)
      details.push(...item.batch.records)
    }
    if(scene.length&&!opt.plan)part('horizon',[],[],null,0,m=>skyline(m))
    for(const r of d.routes){
      const {adjacent,piers,blockers}=dependencies.get(r.id)
      const ids=adjacent.map(b=>b.o.id)
      const key=[routeState(r),adjacent.map(b=>[b.o.id,b.o.type,b.p,b.dir,b.w,b.d,b.low]),piers,blockers,r.id===opt.selected,r.id===opt.preview]
      part('route/'+r.id,key,[r.id,...ids],null,0,(m,local)=>infrastructure(m,local,opt,r))
    }
    part('links',d.links,[],null,0,(m,local)=>infrastructure(m,local,opt))
    for(const b of d.blocks){
      const o=b.o,reach=Math.hypot(b.w,b.d)/2
      const {others,routes}=dependencies.get(o.id)
      const ids=[o.id,...others.map(t=>t.o.id),...routes.map(r=>r.id)]
      const {spaces,...shape}=o
      const key=[shape,b.feet,b.links,others.map(t=>[t.o.type,t.box]),routes.map(routeState),o.id===opt.selected,o.id===opt.preview]
      const center=point3(b.p,b.high*.5)
      part('block/'+o.id,key,ids,center,Math.hypot(reach,b.high*.5)+11,(m,local)=>block(m,local,b,opt))
    }
    for(const zone of d.places){
      const {source}=zone
      const key=[zone.kind,zone.natural,zone.cells,zone.fences,zone.utility,zone.items,zone.path,zone.seed,source?.id===opt.selected,source?.id===opt.preview]
      const center=zone.poly.reduce((a,b)=>add(a,mul(b,1/zone.poly.length)),[0,0])
      const radius=Math.max(...zone.cells.flat().map(p=>Math.hypot(...sub(p,center))))+6
      part(zone.id,[key,zone.owners],zone.owners,point3(center,2),radius,m=>placeMesh(m,zone,opt))
    }
    const changed=rebuilt.length||next.size!==cache.size||batches.some((batch,i)=>geometry?.batches[i]!==batch)
    if(changed||!geometry){
      geometry={...pack(batches),batches}
      const emitters=batches.flatMap(b=>b.emitters)
      const boxes=d.blocks.filter(b=>b.low<2).map(b=>b.box)
      const signature=JSON.stringify([emitters,boxes])
      if(lightKey!==signature){
        lights=gridLights(emitters,boxes)
        lightKey=signature
      }
    }
    cache=next
    const stats=batchStats(batches,rebuilt,start,geometry.vertices.byteLength)
    return {...geometry,lights,events,derived:d,details,stats}
  }
}
export const buildMetro=metroBuilder()
