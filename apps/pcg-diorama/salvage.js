import {add,sub,mul,mix,norm,distance,random,color} from './geometry.js'
import {kit,tar,ink,iron,alloy,bone,gold,red,teal,white,amber} from './metro-kit.js'

const rust=color('a3502f'),timber=color('b38455'),cement=color('99958a')
export function enclosure(m,zone){
  for(const [i,[a,b]] of zone.fences.entries()){
    const length=distance(a,b),dir=norm(sub(b,a)),out=[-dir[1],dir[0]]
    const n=Math.ceil(length/2.85),w=length/n
    const f={dir,out,a:Math.atan2(dir[1],dir[0]),p:add(a,mul(out,.09))}
    const {box,pos}=kit(m,f),h=zone.kind==='underpass'?1.18:1.92
    for(let j=0;j<=n;j++){
      const x=j*w
      box(x,h/2+.2,0,.086,h+.14,.086,iron,3)
      box(x,.32,0,.18,.32,.18,alloy)
      if(j===n)break
      const mid=x+w/2,t=random(zone.seed+i,j)
      if(zone.kind==='yard'&&t<.29){
        const c=t<.105?rust:t<.2?teal:alloy
        box(mid,h/2+.23,0,w-.08,h-.16,.056,c,3)
        for(let k=1;k<10;k++)box(x+w*k/10,h/2+.23,0,.049,h-.16,.085,mul(c,.78),3)
      }else{
        m.strip(pos(x,.32,0),pos(x,h+.13,0),pos(x+w,h+.13,0),pos(x+w,.32,0),alloy,32,0,0,w,h-.19)
      }
      if(t>.84){
        box(mid,h*.66+.2,0,.61,.34,.09,ink)
        for(const k of [-1,0,1])box(mid+k*.17,h*.66+.2,0,.082,.23,.1,gold,0,1.22)
      }
    }
    for(const y of [.31,h+.13])box(length/2,y,0,length,.048,.053,iron,3)
  }
}
export function salvage(m,f,item,seed){
  const {box,beam}=kit(m,f)
  const t=item.type,s=item.r/1.17
  if(t==='scrap'){
    for(let i=0;i<9;i++){
      const x=(random(i,seed)-.5)*s*1.2,z=(random(seed,i)-.5)*s*1.2
      const h=.09+random(i+seed,1)*.16
      box(x,.16+h/2,z,s*(.23+random(seed+i)*.4),h,.29*s,[rust,cement,alloy,timber][i%4],0,z*.63,x*.24)
    }
    box(0,.44,0,1.14*s,.065,.18*s,timber,0,-.25)
  }else if(t==='pallets'||t==='blocks'){
    const n=2+Math.floor(random(seed)*3)
    for(let i=0;i<(t==='blocks'?1:n);i++){
      const y=.23+i*.19,x=.14*random(seed,i)-.07
      for(const k of [-1,0,1])box(x+k*.57,y,0,.12,.14,1.14,timber)
      for(let j=-3;j<=3;j++)box(x,y+.097,j*.165,1.46,.05,.132,mul(timber,.88+random(i,j)*.34))
    }
    if(t==='blocks'){
      for(let i=0;i<n;i++)for(let j=-1;j<=1;j++){
        box(.45*j,.48+i*.275,0,.43,.26,1.05,mul(cement,.81+random(i,j)*.3),4)
      }
      for(const x of [-.39,.39])box(x,.35+n*.137,0,.035,n*.275+.014,1.064,iron)
    }
  }else if(t==='pipes'){
    for(const k of [-1,1])box(k*.52,.23,0,.17,.14,1.31,timber)
    for(const [z,y] of [[-.32,.61],[.32,.61],[0,1.15]]){
      beam([-.84,y,z],[.84,y,z],.31,cement,12)
      beam([-.851,y,z],[.851,y,z],.232,ink,12)
      for(const x of [-.7,.7])beam([x-.025,y,z],[x+.025,y,z],.318,rust,12)
    }
  }else if(t==='barrier'){
    box(0,.31,0,2,.29,.63,cement,4)
    box(0,.66,0,1.94,.49,.36,cement)
    box(0,.87,0,1.95,.29,.39,tar)
    for(let k=-3;k<=3;k++)box(k*.26,.87,0,.11,.16,.405,gold,0,1.1)
    for(const k of [-1,1])box(k*.83,1.09,0,.12,.16,.15,amber,11)
  }else if(t==='cone'){
    box(0,.2,0,.45,.074,.45,ink)
    beam([0,.23,0],[0,.86,0],.19,red,9,.044)
    beam([0,.48,0],[0,.58,0],.142,bone,9,.119)
  }else if(t==='drums'){
    for(const [i,[x,z]] of (s<.8?[[0,0]]:[[-.4,-.28],[.38,-.24],[0,.4]]).entries()){
      beam([x,.17,z],[x,1.05,z],.307,i===2?teal:rust,12)
      for(const y of [.19,.52,.91,1.04])beam([x,y,z],[x,y+.037,z],.324,y===.91?bone:iron,12)
      box(x,.71,z,.28,.2,.626,gold)
    }
  }else if(t==='ties'||t==='rails'){
    for(const k of [-1,1])box(k*.86,.22,0,.14,.12,1.16,timber)
    for(let i=-2;i<=2;i++)for(let j=0;j<3;j++){
      const z=i*.217,y=.36+j*.173
      box(0,y,z,2.62,.15,t==='rails'?.068:.196,t==='rails'?rust:timber)
      if(t==='rails')box(0,y+.06,z,2.62,.048,.168,alloy,3)
    }
  }else if(t==='reel'){
    beam([0,.85,-.39],[0,.85,.39],.54,tar,12)
    for(let i=-4;i<=4;i++)beam([0,.85,i*.08],[0,.85,i*.08+.05],.567,iron,12)
    for(const k of [-1,1]){
      beam([0,.85,k*.38],[0,.85,k*.47],.68,timber,12)
      beam([0,.85,k*.47],[0,.85,k*.49],.21,ink,12)
    }
  }else if(t==='cabinet'){
    const w=item.r*1.44
    box(0,.94,0,w,1.54,w*.59,alloy,3)
    box(0,1.72,0,w+.04,.09,w*.62,tar)
    for(const k of [-1,1]){
      box(w*.23*k,.92,0,w*.44,1.4,w*.61,iron,3)
      for(let j=0;j<5;j++)box(w*.23*k,.42+j*.062,0,w*.33,.034,w*.64,ink)
    }
    box(0,1.23,0,w*.22,.24,w*.66,gold)
    box(0,1.23,0,w*.13,.052,w*.67,tar)
  }else if(t==='weeds'){
    for(let i=0;i<7;i++){
      const x=random(i,seed)-.5,z=random(seed,i)-.5
      beam([x*.33,.16,z*.33],[x*.66,.31+.43*random(i+1,seed),z*.66],.047,mix(color('566132'),color('c8ad59'),random(seed,i)),4,.006)
    }
  }
}
