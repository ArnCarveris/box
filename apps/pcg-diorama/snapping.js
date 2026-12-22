import {add,atStation,clamp,distance,dot,mul,nearest,norm,sub} from './geometry.js'

const roadTolerance=1.15

function curveFrame(curve,p) {
  const hit=nearest(p,curve.points)
  const {stations}=curve
  const i=hit.segment
  const station=stations[i]+hit.t*(stations[i+1]-stations[i])
  const before=atStation(curve,station-.32).p,after=atStation(curve,station+.32).p
  const chord=sub(after,before)
  const dir=Math.hypot(...chord)>.001?norm(chord):atStation(curve,station).dir
  return {origin:hit.p,dir,station}
}

function roadside(o,curve,frame) {
  const {origin,dir,station}=frame
  const normal=[-dir[1],dir[0]],delta=sub([o.x,o.z],origin)
  const offset=dot(delta,normal),side=mul(normal,Math.sign(offset))
  const verge=curve.width*.5+.18
  const setback=o.d*.5+verge
  if (Math.abs(offset)<setback-roadTolerance) return null
  if ((station===0||station===curve.length)&&Math.abs(dot(delta,dir))>.12) return null

  const reach=o.w*.5+verge
  let bend=0
  for (let i=1;i<curve.points.length;i++) {
    if (curve.stations[i]<station-2*reach||curve.stations[i-1]>station+2*reach) continue
    const a=sub(curve.points[i-1],origin),b=sub(curve.points[i],origin)
    const x=dot(a,dir),z=dot(b,dir)
    if (Math.min(x,z)>reach||Math.max(x,z)<-reach) continue
    const y=dot(a,side),v=dot(b,side)
    const height=u=>Math.abs(z-x)<1e-6?Math.max(y,v):y+(v-y)*clamp((u-x)/(z-x),0,1)
    bend=Math.max(bend,height(-reach),height(reach))
  }
  return add(origin,mul(side,setback+bend))
}

export function snapBuilding(o,curves,bounds,wallHit=null) {
  const tower=o.type==='tower',center=[o.x,o.z]
  const target=tower?'wall':'path'
  let best=null
  for (const curve of curves) {
    if (curve.type!==target||!curve.length) continue
    const picked=tower&&wallHit&&curve.id===wallHit.id
    const p=picked?wallHit.p:center
    const frame=curveFrame(curve,p)
    const q=tower?frame.origin:roadside(o,curve,frame)
    if (!q) continue
    const travel=distance(p,q)
    if (travel>(tower?curve.width*.5+.55:roadTolerance)) continue
    const score=picked?-1:travel
    if (best&&(score>best.score||score===best.score&&curve.id>best.id)) continue
    const [dx,dz]=frame.dir
    const extent=tower&&o.shape==='round'?[o.w,o.w]:
      [Math.abs(dx)*o.w+Math.abs(dz)*o.d,Math.abs(dz)*o.w+Math.abs(dx)*o.d]
    if (q.some((v,i)=>Math.abs(v)+extent[i]*.5>bounds[i])) continue
    const angle=Math.atan2(dz,dx)*180/Math.PI
    const aligned=angle+180*Math.round(((o.rotation??0)-angle)/180)
    const rotation=(aligned+540)%360-180
    best={object:{...o,x:q[0],z:q[1],rotation},id:curve.id,target,score}
  }
  return best
}
