import {add,mul,point2,point3,sub,distance} from './geometry.js'
import {fits} from './parcels.js'
import {axes,lens} from './render.js'
import {signed,near,sample} from './metro.js'

function siteView(d,e) {
  const {p,y,rule,look}=e
  if(['court','terrace','greenbelt','park','garden','alley','walk','plaza','yard','railside','underpass'].includes(rule)){
    const zone=d.places.find(z=>z.id===e.source)
    if(zone?.fences){
      let best
      const focus=zone.items.find(t=>['pergola','cafe','skip','reel','barrier','tree'].includes(t.type))
      const aim=focus?.p??p
      const skip=Math.max(1,Math.floor(zone.boundary.length/48))
      for(let i=0;i<zone.boundary.length;i+=skip){
        const [a,b]=zone.boundary[i]
        const center=mul(add(a,b),.5)
        const delta=sub(aim,center),range=distance(aim,center)
        if(range<2)continue
        const q=add(center,mul(delta,.9/range))
        if(!fits(zone,q,.4)||zone.items.some(t=>distance(q,t.p)<t.r+.26))continue
        if(range>18||[.15,.3,.5,.7,.85].some(t=>!fits(zone,add(q,mul(sub(aim,q),t)),.18)))continue
        const yaw=Math.atan2(-delta[0],-delta[1]),pitch=.105
        const score=Math.min(14,zone.items.length)+(focus?9:0)-Math.abs(9-range)
        if(!best||score>best.score)best={target:add(point3(q,1.81),mul(axes({yaw,pitch}).forward,6)),scale:lens*6,pitch,yaw,score}
      }
      if(best)return best
    }
    if(zone?.path&&rule!=='walk'){
      const [a,b]=zone.sockets,dir=sub(b,a)
      const yaw=Math.atan2(-dir[0],-dir[1]),pitch=.065
      const eye=point3(add(a,mul(dir,.04)),1.79)
      return {target:add(eye,mul(axes({yaw,pitch}).forward,8)),scale:lens*8,yaw,pitch,score:zone.items.length}
    }
    const radius=Math.max(...zone.cells.flat().map(q=>distance(p,q)))
    return {target:point3(p,.35),scale:Math.max(5,radius*.91),pitch:1.51,yaw:look?Math.atan2(...look):0,score:0}
  }
  if(rule==='merge'){
    const yaw=Math.atan2(look[0],look[1])
    return {target:point3(p,y),yaw,pitch:.48,scale:9,score:1}
  }
  const close=['cooling','frontage','verge','pedestrian','fire'].includes(rule)
  const portal=rule==='portal'||rule==='arcadePass'
  const below=rule==='transfer'
  const range=below?29:close?9:portal?18:23
  const pitch=below?-.24:look?.119:rule==='drumAd'?-.14:.41
  const heading=look?Math.atan2(look[0],look[1]):0
  const target=point3(p,below?Math.max(3,y-1.42):y)
  let best
  for(const angle of look?[.49,-.49,.23,-.23,.8,-.8]:[0,1.57,-1.57,3.14,.47,-.47,2.24,-2.24]) {
    const yaw=heading+angle
    const forward=axes({yaw,pitch}).forward
    let length=range
    for(let t=2.4;t<=range;t+=.7){
      const v=sub(target,mul(forward,t)),q=point2(v)
      const inside=d.blocks.some(b=>v[1]>b.low-1&&v[1]<b.high+.95&&signed(b,q)<.95)
      if(inside||v[1]<1.1){length=t-.7;break}
      if(t>(portal?7:3)&&d.routes.some(r=>{
        const a=near(r,q),h=v[1]-a.y
        return a.d<r.radius+.2&&h>-1.22&&h<(r.rail?3.92:.67)
      })){length=t-.7;break}
    }
    const score=length-.012*Math.hypot(...p)-.1*Math.abs(angle)+(portal&&look?12:0)
    if(!best||score>best.score)best={score,yaw,pitch,target,scale:Math.max(1.37,length*lens)}
  }
  return best
}

export function focusMetro(d,events) {
  for(const e of events)e.view=siteView(d,e)
  events.sort((a,b)=>b.view.score-a.view.score)
}

export function streetView(d,name) {
  if(name==='skyline'){
    const points=d.blocks.map(b=>b.p).concat(d.routes.flatMap(r=>r.o.points))
    const middle=mul(points.reduce(add,[0,0]),1/Math.max(points.length,1))
    const radius=Math.max(26,...points.map(p=>distance(p,middle)))
    return {target:point3(middle,12),yaw:.32,pitch:.29,scale:radius*.55}
  }
  const r=d.routes.find(r=>name==='train'?r.rail:!r.rail)??d.routes[0]
  if(!r){
    const b=d.blocks[0]
    return {target:point3(b?.p??[0,0],b?b.low+6:0),scale:16,pitch:.09,yaw:b?-b.a+.37:0}
  }
  if(name==='train'&&r.rail){
    const portals=d.events.filter(e=>e.rule==='portal'&&e.look)
    if(portals.length){focusMetro(d,portals);return portals[0].view}
  }
  const q=sample(r,r.length*.23),yaw=Math.atan2(-q.dir[0],-q.dir[1])+(r.rail?.47:.11)
  const eye=point3(add(q.p,mul(q.out,r.rail?7:r.width*.16)),q.y+(r.rail?5:1.74))
  const pitch=r.rail?.26:-.174
  return {target:add(eye,mul(axes({yaw,pitch}).forward,10)),scale:lens*10,yaw,pitch}
}
