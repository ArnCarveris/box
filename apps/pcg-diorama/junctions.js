import {add,atStation,dot,mul,nearest,sub,joinOffset,clamp} from './geometry.js'
import {gradeLimit,constrainGrade,pointValue} from './profiles.js'

export function joinTarget(routes,p){
  let target
  for(const r of routes){
    if(r.rail||r.type==='junction')continue
    const q=nearest(p,r.points)
    if(q.d>r.width/2+1.8||target&&q.d>=target.d)continue
    const i=q.segment,s=r.stations[i]+q.t*(r.stations[i+1]-r.stations[i])
    target={id:r.id,u:s/r.length,p:q.p,d:q.d}
  }
  return target
}

function intersectEdge(r,e){
  const {host,side,k,s}=e
  const widths=[0,0]
  let min=Infinity,max=-Infinity,run=0
  const curb=e.y<.26?3.55:.46
  for(let j=0;j<r.points.length;j++){
    const i=k?r.points.length-1-j:j,t=k?r.length-r.stations[i]:r.stations[i]
    if(t>r.length*.5)break
    const cross=joinOffset(r.points,i,r.width/2)
    let inside=false
    for(const sign of [-1,1]){
      const point=add(r.points[i],mul(cross,sign))
      const q=nearest(point,host.points)
      const u=host.stations[q.segment]+q.t*(host.stations[q.segment+1]-host.stations[q.segment])
      const sample=atStation(host,u),out=[-sample.dir[1]*side,sample.dir[0]*side]
      const d=dot(sub(point,sample.p),out)-host.width/2
      if(d<curb+.15){
        inside=true
        widths[sign===1?1:0]=t+.25
        let location=u-s
        if(host.closed)location-=Math.round(location/host.length)*host.length
        min=Math.min(min,location)
        max=Math.max(max,location)
      }
      if(d<.05){
        run=t
        const v=add(sample.p,mul(out,host.width/2-.025))
        r.trim[i]??={}
        r.trim[i][sign]={p:v,y:host.deck(u)}
      }
    }
    if(!inside)break
  }
  if(!Number.isFinite(min))r.problem='Move the ramp end closer to the road'
  e.run=run
  e.widths=widths
  e.mouth={side,s:s+(min+max)/2,gap:(max-min)/2+.39,id:r.id}
}

export function trimSection(r,i){
  const cut=r.trim?.[i]
  if(!cut)return
  const delta=joinOffset(r.points,i,r.width/2)
  const y=r.deck(r.stations[i])
  const a=cut[-1]??{p:sub(r.points[i],delta),y},b=cut[1]??{p:add(r.points[i],delta),y}
  return (x,h=0)=>{
    const t=clamp(x/r.width+.5,0,1)
    const p=add(a.p,mul(sub(b.p,a.p),t))
    return [p[0],a.y+(b.y-a.y)*t+h,p[1]]
  }
}

export function ramp(o,hosts,corridor){
  const points=o.points.slice(),ends=[]
  if(!o.closed)for(const k of [0,1]){
    const i=k?points.length-1:0
    const socket=o.joins?.[k]??joinTarget(hosts,points[i])
    const host=hosts.find(t=>t.id===socket?.id)
    if(!host)continue
    const s=host.length*socket.u,{p,dir}=atStation(host,s)
    const out=[-dir[1],dir[0]]
    const delta=sub(o.points[k?i-1:1],p)
    const side=dot(out,delta)<0?-1:1
    points[i]=add(p,mul(out,side*Math.max(0,(host.width-o.width)/2-.15)))
    ends.push({k,host,s,side,p,dir,y:host.deck(s)})
  }
  const r=corridor({...o,points})
  r.o=o
  r.ends=ends
  if(!ends.length)return r
  r.trim=[]
  const limit=gradeLimit(r)/100
  const pins=ends.map(e=>{
    intersectEdge(r,e)
    return {y:e.y,s:e.k?r.length-e.run:e.run}
  })
  if(pins.length===2&&Math.abs(pins[1].y-pins[0].y)>(pins[1].s-pins[0].s)*limit+.0001){
    r.problem='Ramp too steep · lengthen the route or increase maximum grade'
    return r
  }
  if(ends.length===2&&pins[1].s-pins[0].s<1){
    r.problem='Draw the ramp outside the road before rejoining'
    return r
  }
  const start=ends.find(e=>!e.k),end=ends.find(e=>e.k)
  const a=start?.run??0,b=r.length-(end?.run??0)
  const lo=start?.y??pointValue(o,0),hi=end?.y??pointValue(o,points.length-1)
  const requested=r.request
  const sculpted=o.heights?.slice(1,-1).some(v=>v!=null)
  r.request=s=>{
    if(s<=a)return lo
    if(s>=b)return hi
    let y=sculpted?requested(s):lo+(hi-lo)*(s-a)/(b-a)
    for(const pin of pins)y=Math.min(y,pin.y+Math.abs(s-pin.s)*limit)
    return y
  }
  constrainGrade(r)
  return r
}

export function connect(r,note,relations){
  if(r.ends.some(e=>Math.abs(r.deck(e.k?r.length:0)-e.host.deck(e.s))>.035)){
    r.problem='Ramp blocked · move the connection or adjust the grade'
    return
  }
  for(const e of r.ends){
    const {host,s,k,p}=e
    const y=host.deck(s)
    const {mouth,widths}=e
    host.merges.push(mouth)
    if(host.closed&&(mouth.s-mouth.gap<0||mouth.s+mouth.gap>host.length))host.merges.push({...mouth,s:mouth.s+(mouth.s<host.length/2?host.length:-host.length)})
    for(const side of [-1,1])r.merges.push({side,s:k?r.length:0,gap:widths[side===1?1:0],id:host.id})
    relations.push({from:host.id,to:r.id,p,y,kind:'merge'})
    const center=atStation(host,mouth.s)
    const out=[-center.dir[1]*mouth.side,center.dir[0]*mouth.side]
    const approach=mul(center.dir,mouth.s<s?1:-1)
    note('merge',add(center.p,mul(out,host.width/2)),host.deck(mouth.s)+.17,sub(approach,mul(out,.56)))
  }
}
