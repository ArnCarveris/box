import {trimSection} from './junctions.js'
import {rectangle,loft} from './primitives.js'
import {add,mul,point3,random,joinOffset} from './geometry.js'
import {offset} from './layout.js'
import {ease} from './profiles.js'
import {sample,blocked,near,frame,facing,signed,atGrade} from './metro.js'
import {kit,rope,pi,ink,tar,iron,alloy,dust,bone,red,gold,teal,blue,white,hot,cyan,pink,amber,grass,glass,clay} from './metro-kit.js'

function track(m,d,r,selected,quick) {
  const w=r.width/2
  const step=[]
  for(let i=0;i<r.points.length;i++){
    if(quick&&i%4&&i<r.points.length-1)continue
    const p=r.points[i]
    const s=r.stations[i],y=r.deck(s)
    const k=joinOffset(r.points,i,1),raise=r.rail?1:ease((y-.2)/1.85)
    step.push({s,y,raise,v:trimSection(r,i)??((x,h=0)=>point3(add(p,mul(k,x)),y+h))})
  }
  for(let i=1;i<step.length;i++){
    const a=step[i-1],b=step[i],s=(a.s+b.s)*.5,y=(a.y+b.y)*.5
    const strip=(x,h,z,t,col,mat=0,xx=x,hh=h,zz=z,tt=t)=>m.strip(a.v(x,h),a.v(z,t),b.v(zz,tt),b.v(xx,hh),col,mat,a.s,x,b.s,z)
    const open=k=>r.merges.some(c=>c.side===k&&Math.abs(c.s-s)<c.gap)
    const junction=r.crossings.some(c=>Math.abs(c.s-s)<c.gap)
    const tunnel=r.holes.some(([lo,hi])=>s>lo&&s<hi)
    const paint=r.crossings.every(c=>Math.abs(c.s-s)>c.gap+4.6)
    strip(-w,0,w,0,r.rail?iron:tar,r.rail?4:1)
    if(selected)strip(-w,.037,w,.037,teal,15)
    if(quick){
      for(const k of [-1,1])if(!open(k))strip(k*w,0,k*w,.64,r.rail?red:gold)
      strip(-.13,.058,.13,.058,r.rail?cyan:gold,11)
      continue
    }
    if(y>.18){
      strip(w,-.98,-w,-.98,iron,4)
      for(const k of [-1,1]) {
        strip(k*w,0,k*(w-.5),-.98,dust,4)
        strip(k*(w-.86),-.99,k*(w-1.21),-.99,red)
        strip(k*w,-.13,k*w,-.29,gold,3)
      }
    }
    if(junction)continue
    for(const k of [-1,1]){
      const x=k*w
      if(open(k)){
        if(!r.ends&&paint&&s%3<1.35)strip(x-k*.29,.028,x-k*.42,.028,bone,8)
        continue
      }
      if(r.rail) {
        strip(k*.77,.18,k*.88,.18,bone,3)
        strip(k*.77,.18,k*.77,.06,iron)
        strip(x,.04,x,.66,alloy,4)
        strip(x,.66,x-k*.2,.66,red,3)
        strip(x-k*.07,.56,x-k*.07,.615,cyan,11)
      } else {
        const h=.18+.68*a.raise,t=.18+.68*b.raise
        const curb=tunnel||r.ends ? .45 : 3.54
        const u=x+k*(curb-(curb-.46)*a.raise),v=x+k*(curb-(curb-.46)*b.raise)
        strip(x,0,x,h,dust,4,x,0,x,t)
        strip(x,h,u,h,alloy,2,x,t,v,t)
        strip(u,h,u,-.15,iron,4,v,t,v,-.15)
        if(a.raise>.8)strip(x-k*.024,.43,x-k*.024,.53,gold,8)
        if(!r.ends&&y<.2&&!tunnel&&!blocked(r,s,2.1))strip(x+k*1.54,.192,x+k*1.84,.192,gold,8)
        if(paint) {
          if(!r.ends)strip(k*.079,.018,k*.16,.018,gold,8)
          strip(x-k*.29,.018,x-k*.42,.018,bone,8)
          if(w>4.6&&s%5.6<2.57)strip(x*.48,.022,x*.48+k*.132,.022,white,8)
        }
      }
    }
  }
  if(quick)return
  for(let s=1;s<r.length;s+=r.rail?.74:3.7) {
    const q=sample(r,s),{box,beam}=kit(m,q)
    if(r.rail)box(0,q.y+.058,0,.25,.1,w*1.27,tar)
    if(!blocked(r,s,.6)&&q.y>1.25&&(r.rail?Math.round(s/.74)%6===1:true)) {
      box(0,q.y-.86,0,.31,.46,r.width-.29,tar,3)
      for(const k of [-1,1]) {
        box(0,q.y-.28,k*w,.21,1.19,.21,alloy,3)
        box(0,q.y-.43,k*(w+.09),.13,.35,.11,amber,11)
      }
    }
  }
  if(!r.rail)for(let s=5;s<r.length-2;s+=10.14){
    const q=sample(r,s),{box,beam}=kit(m,q)
    if(r.ends)continue
    if(q.y>1.1){
      if(w>=4&&s%3.5>1.5&&!blocked(r,s,3.1)&&Math.abs(r.deck(s-2)-r.deck(s+2))<.19){
        const k=s%6>3?1:-1
        car(m,{...q,p:offset(q,0,-k*w*.54)},k,Math.floor(s))
      }
      continue
    }
    if(blocked(r,s,4.6)||q.y>.14)continue
    for(const k of [-1,1]){
      const z=k*(w-.29)
      box(0,q.y+.025,z,1.26,.032,.52,iron,3)
      for(let i=-5;i<=5;i++)box(i*.1,q.y+.05,z,.063,.02,.42,ink)
    }
    const z=w*.29
    beam([0,q.y+.012,z],[0,q.y+.038,z],.462,iron,18)
    beam([0,q.y+.04,z],[0,q.y+.046,z],.379,tar,16)
    for(let i=-2;i<=2;i++)box(i*.096,q.y+.055,z,.04,.02,.54,iron)
  }
  for(const c of r.crossings) for(const k of [-1,1]) {
    if(c.s+k*(c.gap+3)<0||c.s+k*(c.gap+3)>r.length)continue
    const q=sample(r,c.s+k*(c.gap+1.94)),t=frame(q.p,mul(q.dir,k)),{box,beam}=kit(m,t)
    for(let x=-w+.48;x<w-.23;x+=.77)box(0,q.y+.058,x,3.1,.025,.41,gold,8)
    box(2.04,q.y+.054,-w/2,.3,.03,w-.44,bone,8)
    const z=-w-.74
    beam([0,.21,z],[0,5.45,z],.114,iron,9)
    beam([0,5.36,z],[0,5.36,-w*.32],.087,iron)
    beam([0,4.43,z],[0,5.36,z+1.25],.065,iron)
    box(0,.57,z,.36,1.08,.39,tar)
    const face=kit(m,facing(offset(t,0,-w*.52),t.dir))
    face.box(0,4.98,0,1.61,.72,.31,ink)
    const back=kit(m,facing(offset(t,0,-w*.52),mul(t.dir,-1)))
    back.text(0,4.98,.186,1.54,.57,32+r.id%16,bone)
    for(let j=0;j<3;j++)face.box(-.45+.45*j,4.98,-.158,.36,.64,.012,iron)
    for(let j=-1;j<=1;j++){
      face.box(j*.47,5.24,.21,.43,.045,.34,iron)
      face.panel(j*.47,4.94,.17,.35,.35,j===(r.id%2?1:-1)?(j<0?hot:cyan):tar,9)
    }
    for(let i=0;i<3;i++){
      const a=pos=>point3(offset(t,0,pos),5.4+i*.113)
      rope(m,a(z),a(-w*.32),.31+i*.19,.022,ink,7)
    }
    const name=kit(m,facing(offset(t,0,z+1.16),t.dir))
    name.box(0,3.88,0,2.84,.64,.12,teal)
    name.text(0,3.88,.075,2.75,.56,32+r.id%16)
    kit(m,facing(offset(t,0,z+1.16),mul(t.dir,-1))).text(0,3.88,.075,2.75,.56,32+r.id%16)
    for(const j of [-1,1])for(let i=0;i<3;i++) {
      const x=2.07+i*.73
      beam([x,.24,j*(w+.38)],[x,1.16,j*(w+.38)],.08,ink)
      box(x,1.03,j*(w+.38),.164,.12,.165,gold,8)
    }
  }
}

function train(m,r) {
  const center=r.length*.51
  for(let i=-2;i<=2;i++) {
    const s=center+i*8.11
    if(s<4||s>r.length-4)continue
    const q=sample(r,s),t=kit(m,q),y=q.y
    const grade=(r.deck(s+4)-r.deck(s-4))/8
    const box=(x,h,z,w,b,d,c,mat)=>t.box(x,y+h+x*grade,z,w,b,d,c,mat,grade)
    box(0,.67,0,7.96,.76,2.63,ink)
    box(0,1.33,0,7.78,1.17,2.94,bone,3)
    box(0,2.51,0,7.75,1.33,2.93,glass,12)
    box(0,3.28,0,7.83,.39,2.85,red,3)
    box(0,3.58,0,6.16,.26,2.14,alloy,7)
    for(const k of [-1,1]){
      box(0,1.42,k*1.481,7.74,.24,.045,red)
      box(0,1.6,k*1.49,7.77,.075,.04,cyan,11)
      for(let j=-3;j<=3;j++) {
        box(j*1.05,2.54,k*1.48,.091,1.23,.043,iron)
        box(j*1.05+.3,2.93,k*1.49,.51,.046,.031,white,11)
      }
      box(-2.45,1.95,k*1.515,1.32,2.14,.072,teal)
      box(-2.45,2.47,k*1.57,1.15,.87,.07,ink)
      box(-2.45,1.95,k*1.61,.035,2.14,.033,iron)
      box(3.91,1.53,k*1.03,.1,.184,.52,white,11)
    }
    box(-4,2,0,.31,2.47,2.47,tar,7)
  }
}

function car(m,q,k,id) {
  const f=frame(q.p,mul(q.dir,k)),{pos,box,beam,lamp}=kit(m,f),y=q.y
  const body=[teal,red,alloy,tar,gold,bone,blue][id%7]
  const levels=[[.16,-2.24,2.18,.85],[.49,-2.38,2.43,.99],[.83,-2.26,2.26,.944],[1,-1.73,1.24,.87],[1.51,-1.06,.51,.736]]
  let prev
  for(const [j,[h,l,r,z]] of levels.entries()){
    const ring=[[l,z],[r,z],[r,-z],[l,-z]].map(([x,d])=>pos(x,y+h,d))
    if(prev)for(let n=0;n<4;n++){
      const t=(n+1)%4
      m.quad(prev[n],prev[t],ring[t],ring[n],j===4?glass:j===1?ink:body,j===4?12:3)
      if(j===4)m.tube(prev[n],ring[n],.046,.055,body,6)
    }
    prev=ring
  }
  box(-.27,y+1.53,0,1.71,.077,1.54,body,3)
  for(const j of [-1,1]){
    box(.04,y+1.19,j*.828,.12,.62,.079,ink)
    box(.91,y+1.05,j*.998,.27,.13,.23,body,3)
    box(0,y+.554,j*.99,2.34,.069,.062,iron)
    box(j*2.36,y+.62,0,.111,.192,1.76,ink)
    box(j*2.426,y+.65,0,.025,.06,1.74,j>0?white:hot,11)
    lamp(j*2.62,y+.64,0,j>0?white:hot,2.6)
    for(const a of [-1,1]){
      const x=a*1.51
      beam([x,y+.373,j*.78],[x,y+.373,j*1.009],.37,ink,14)
      beam([x,y+.373,j*1.011],[x,y+.373,j*1.023],.244,iron,12)
      for(let v=0;v<5;v++)beam([x,y+.37,j*1.03],[x+.205*Math.cos(v*pi*.4),y+.37+.205*Math.sin(v*pi*.4),j*1.03],.024,alloy,4)
      box(j*2.43,y+.66,a*.64,.081,.133,.37,j>0?white:hot,11)
    }
  }
}

function palm(m,f,seed) {
  const {pos,box,beam}=kit(m,f),h=5.21+random(seed)*2.46
  box(0,.48,0,1.63,.48,1.25,dust,4)
  beam([0,.64,0],[.23,h,0],.189,clay,8,.095)
  for(let i=0;i<16;i++){
    const t=i*2.4,r=1.66+1.16*random(seed,i)
    const at=(s,w)=>pos(.23+Math.sin(t)*s*r+Math.cos(t)*w,h+s*(3.2+random(seed,i)*1.4)-4.2*s*s,Math.cos(t)*s*r-Math.sin(t)*w)
    for(let k=0;k<5;k++){
      const a=k/5,b=(k+1)/5
      m.quad(at(a,-.19*(1-a)),at(b,-.155*(1-b)),at(b,.19*(1-b)),at(a,.155*(1-a)),mul(grass,.71+random(i,seed)*.77))
    }
  }
}

function roadside(m,d,r) {
  const w=r.width/2
  for(const k of [-1,1]) {
    let prev
    for(let s=k>0?4:9;s<r.length-1;s+=13.4) {
      const q=sample(r,s),p=offset(q,0,k*(w+(q.y<.3?.86:.16))),y=q.y
      if(blocked(r,s,4.5)||d.blocks.some(b=>signed(b,p)<.6&&b.low<y+6.7)||d.routes.some(t=>t!==r&&near(t,p).d<t.radius+.9&&near(t,p).y-y<7.1&&near(t,p).y-y>-1)) {prev=null;continue}
      const f=frame(p,mul(q.dir,-k)),{pos,box,beam,lamp,sign}=kit(m,f)
      beam([0,y+.1,0],[0,y+6.61,0],.098,alloy,7,.066)
      box(0,y+.79,0,.3,1.38,.3,iron,3)
      box(0,y+6.44,.87,.17,.17,2.56,iron)
      box(0,y+6.31,1.93,.41,.16,1.23,white,11)
      lamp(0,y+5.97,1.88,white,6)
      beam([0,y+5.42,0],[0,y+6.39,1],.058,iron)
      if(y>.44)continue
      box(.53,y+3.89,0,.92,1.77,.087,tar)
      sign(.53,y+3.89,.052,.86,1.7,Math.floor(s)%8)
      if(prev){
        for(let i=0;i<4;i++)rope(m,prev[i],pos(0,y+6.57,-.12-i*.14),.74+.17*i,.024+i*.006)
        d.note('serviceWire',p,5.6,f.out)
      }
      prev=[0,1,2,3].map(i=>pos(0,y+6.57,-.12-i*.14))
      d.note('verge',p,2.3,f.out)
      if (!blocked(r,s+4,3.25)&&s+6<r.length&&atGrade(r,s+6)) {
        const next=sample(r,s+4)
        if(w>5.3)car(m,{...next,p:offset(next,0,k*(w-1.65))},-k,Math.floor(s+r.id))
        if(random(r.id,s)>.4)palm(m,frame(offset(next,0,k*(w+1.28)),q.dir),s)
        else {
          const rail=kit(m,frame(offset(next,0,k*(w+.57)),q.dir))
          for(let i=-3;i<=3;i++)rail.box(i, .83,0,.08,1.25,.08,tar)
          for(let i=0;i<3;i++)rail.box(0,.51+i*.42,0,6.1,.067,.067,i===2?gold:iron)
        }
      }
    }
  }
}
export function infrastructure(m,d,opt,route) {
  if(route){
    const r=route
    m.ghost=r.id===opt.preview
    track(m,d,r,r.id===opt.selected,opt.quick)
    if(!opt.quick) {
      if(r.rail)train(m,r)
      else if(!r.ends)roadside(m,d,r)
    }
  }
  m.ghost=false
  for (const f of d.piers){
    if(f.r!==route)continue
    const {box,beam}=kit(m,f),w=f.r.width,y=f.y
    const levels=[[0,1.85,2.1],[.75,1.48,1.66],[Math.max(.83,y-2.9),1.48,1.66],[y-1,1.84,w*.77]]
    loft(m,levels.map(([h,l,d])=>rectangle(f,l,d,.23).map(p=>point3(p,h))),dust,4)
    box(0,.36,0,2.25,.76,2.37,iron,4)
    box(0,y-1.22,0,1.96,.66,w-.32,dust,4)
    for(let k of [-1,1])beam([0,y-2.91,0],[0,y-1.22,k*w*.37],.48,alloy,5)
  }
  if(route)return
  for(const f of d.links){
    const {box,beam}=kit(m,f),y=f.y
    box(0,y,0,f.len+.54,.54,3.2,iron,4)
    box(0,y+1.51,0,f.len+.21,2.66,2.9,glass,6)
    box(0,y+2.91,0,f.len+.37,.22,3.2,alloy,3)
    if(opt.quick)continue
    const n=Math.ceil(f.len/2.25)
    for(let i=0;i<4;i++){
      const h=y-.36-i*.084
      rope(m,point3(f.p0,h),point3(f.p1,h),Math.min(1.24,f.len*.047)+i*.058,.034+i*.011,ink,14)
    }
    for(let k of [-1,1]) {
      box(0,y+.25,k*1.51,f.len,.099,.125,amber,11)
      for(let i=0;i<n;i++) {
        const x=f.len*(i/n-.5)
        box(x,y+1.46,k*1.51,.13,2.92,.14,iron)
        beam([x,y+.23,k*1.52],[x+f.len/n,y+2.84,k*1.52],.081,iron)
      }
      const t=kit(m,facing(offset(f,0,k*1.62),mul(f.out,k)))
      t.box(0,y+1.5,0,5.83,1.21,.14,teal)
      t.text(0,y+1.5,.083,5.75,1.13,32+Math.floor(f.len)%16)
    }
  }
}
