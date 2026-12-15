import {add, color, point3} from './geometry.js'
import {divide, offset} from './layout.js'

const steel=color('526276'),silver=color('aabec3'),rubber=color('313747')
const light=color('75edff'),amber=color('ffb55e'),copper=color('bd7340')

export const utilityLabels={
  dormer:'Roof intake',banner:'Relay panel',laundry:'Power cables',bunting:'Beacon cable',
  market:'Cargo pallet',windowClutter:'Cooling unit'
}

export function intake(m,c,at,width,bottom,height) {
  const a=width*.5
  m.quad(at(-a,bottom,.022),at(a,bottom,.022),at(a,bottom+height,.022),at(-a,bottom+height,.022),rubber)
  for (const t of divide(.1,.9,.2)) {
    const y=bottom+height*t
    m.quad(at(-a,y,.076),at(a,y,.076),at(a,y+.06,.03),at(-a,y+.06,.03),silver)
    m.tube(at(-a,y,.076),at(a,y,.076),.017,.017,steel,4)
  }
  m.tube(at(-a*.67,bottom,.065),at(a*.67,bottom,.065),.032,.032,light,5)
}

export function relay(m,c,o) {
  const angle=Math.atan2(o.dir[1],o.dir[0])
  const panel=(u,v,z,w,h,d,col)=>m.box(point3(offset(o,u,z),o.y+v),[w,h,d],col,angle)
  panel(0,0,.12,.69,1.4,.23,steel)
  panel(0,.27,.25,.49,.53,.07,rubber)
  for (let i=0;i<4;i++) panel(0,.11+i*.106,.3,.41,.035,.038,light)
  for (const s of [-1,1]) panel(s*.31,0,.22,.068,1.44,.134,silver)
  panel(0,-.37,.23,.43,.23,.08,copper)
  panel(0,-.37,.28,.34,.046,.05,amber)
}

export function cargo(m,c,o) {
  const frame={...o.frame,p:o.p},angle=Math.atan2(frame.dir[1],frame.dir[0])
  const box=(u,y,z,w,h,d,col)=>m.box(point3(offset(frame,u,z),o.y+y),[w,h,d],col,angle)
  box(0,.055,0,1.32,.11,.81,steel)
  for (const s of [-1,1]) {
    const u=.316*s,h=s===1?.56:.71
    box(u,.11+h*.5,0,.56,h,.66,s===1?copper:silver)
    for (const edge of [-1,1]) box(u+edge*.18,.11+h*.5,0,.055,h+.04,.713,rubber)
    box(u,.11+h*.6,.34,.28,.18,.04,steel)
    box(u,.11+h*.6,.367,.2,.045,.03,s===1?amber:light)
  }
}

export function cooling(m,c,o) {
  const f=o.o.f,angle=Math.atan2(f.dir[1],f.dir[0]),w=o.o.w*.86
  m.box(point3(o.p,o.y),[w,.21,.28],steel,angle)
  for (const t of divide(-.41,.41,.09/w)) {
    m.box(point3(offset({...f,p:o.p},t*w,.13),o.y),[.039,.19,.071],silver,angle)
  }
}

export function cables(m,c,link) {
  const pos=(t,i)=>{
    const {p,y}=link.at(t)
    return point3(p,y-i*Math.sin(Math.PI*t)*.16)
  }
  const stops=divide(0,1,.16/link.length)
  for (let k=0;k<(link.flags?1:3);k++) {
    for (let i=1;i<stops.length;i++) m.tube(pos(stops[i-1],k),pos(stops[i],k),.032,.032,k===1?copper:rubber,6)
  }
  for (const end of [link.a,link.b]) {
    m.box(point3(end.p,end.y),[.16,.24,.16],steel)
    m.tube(point3(end.p,end.y),point3(end.o.p,end.y),.061,.061,silver,6)
  }
  if (!link.flags) return
  for (const t of divide(.12,.88,.78/link.length)) {
    const p=pos(t,0)
    m.tube(p,add(p,[0,-.1,0]),.042,.048,rubber,5)
    m.gem(add(p,[0,-.14,0]),[.085,.123,.085],light,8)
  }
}
