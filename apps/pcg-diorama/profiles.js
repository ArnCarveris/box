import {clamp} from './geometry.js'

const defaults={wall:2.48,fence:.98,street:0,junction:0,rail:3.45,highway:2.4}
export const isRoute=o=>['street','highway','junction','rail'].includes(o.type)
export const adjustable=o=>Object.hasOwn(defaults,o.type)
export const defaultHeight=o=>o.h??defaults[o.type]
export const pointValue=(o,i)=>o.heights?.[i]??defaultHeight(o)
export const limits=o=>o.type==='wall'?[.35,5.5]:o.type==='fence'?[.35,3]:[0,8]
export function setHeight(o,i,value) {
  const heights=o.heights?.slice()??o.points.map(()=>null)
  heights[i]=value
  if (heights.every(v=>v==null)) delete o.heights
  else o.heights=heights
}

export function ease(x) {
  const t=clamp(x,0,1)
  return t*t*(3-2*t)
}

export function profile(o,curve) {
  if (!adjustable(o)) return curve
  const {knots}=curve
  const h=knots.map((_,i)=>pointValue(o,curve.closed&&i===knots.length-1?0:i))
  const slope=h.slice(1).map((v,i)=>(v-h[i])/Math.max(.0001,knots[i+1]-knots[i]))
  const tangent=h.map((_,i)=>{
    const a=slope[i-1]??(curve.closed?slope.at(-1):0),b=slope[i]??(curve.closed?slope[0]:0)
    return a*b>0?2*a*b/(a+b):0
  })
  curve.request=s=>{
    if (s<=0) return h[0]
    if (s>=curve.length) return h.at(-1)
    const j=knots.findIndex(x=>x>s),i=j-1
    const length=knots[j]-knots[i],t=(s-knots[i])/length
    return h[i]+(h[j]-h[i])*ease(t)+length*t*(1-t)*((1-t)*tangent[i]-t*tangent[j])
  }
  return curve
}

export const heightAt=(o,s=0)=>o.request?.(s)??defaultHeight(o)
export const deckAt=(r,s)=>r.deck?.(s)??Math.max(.09,heightAt(r,s))
export const liftAt=(r,s)=>ease((deckAt(r,s)-.1)/.75)
export function widthAt(b,s) {
  if (b.type!=='wall'||!b.heights) return b.width
  const h=heightAt(b,s)
  return b.width+Math.max(0,.76-b.width)*ease((h-1.55)/1.3)-Math.max(0,b.width-.53)*ease((2.05-h)/.87)
}

export const gradeLimit=r=>r.grade??(r.type==='rail'?15:25)

export function constrainGrade(r) {
  const {stations}=r,limit=gradeLimit(r)/100,floor=r.type==='rail'?.105:.09
  const y=stations.map(s=>{
    const base=Math.max(floor,heightAt(r,s))
    let height=base
    for (const {a,b,target,run} of r.lifts) {
      const gap=x=>Math.max(a-x,x-b,0)
      const t=ease(1-(r.closed?Math.min(gap(s),gap(s-r.length),gap(s+r.length)):gap(s))/run)
      height=Math.max(height,base+(target-base)*t)
    }
    return height
  })
  for(let pass=0;pass<(r.closed?2:1);pass++){
    if(r.closed)y[0]=y[y.length-1]=Math.max(y[0],y.at(-1))
    for(let i=1;i<y.length;i++)y[i]=Math.max(y[i],y[i-1]-limit*(stations[i]-stations[i-1]))
    for(let i=y.length-2;i>=0;i--)y[i]=Math.max(y[i],y[i+1]-limit*(stations[i+1]-stations[i]))
  }
  r.y=Math.max(...y)
  r.deck=s=>{
    if (s<=0) return y[0]
    if (s>=r.length) return y.at(-1)
    let i=0,j=y.length-1
    while (j>i+1) {
      const k=(i+j)>>1
      if (stations[k]<s) i=k
      else j=k
    }
    return y[i]+(y[j]-y[i])*(s-stations[i])/(stations[j]-stations[i])
  }
}
