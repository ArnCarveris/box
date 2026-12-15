import {add, dot, mix, mul, norm, sub} from './geometry.js'

export function freeIntervals(lo,hi,blocked,min=0) {
  const spans=[]
  for (const [a,b] of blocked.slice().sort((a,b)=>a[0]-b[0])) {
    if (b<=lo || a>=hi) continue
    if (a-lo>min) spans.push([lo,a])
    lo=Math.max(lo,b)
  }
  if (hi-lo>min) spans.push([lo,hi])
  return spans
}

export function divide(lo,hi,maxStep) {
  const n=Math.max(1,Math.ceil((hi-lo)/maxStep))
  return Array.from({length:n+1},(_,i)=>lo+(hi-lo)*i/n)
}

export function offset(frame,u,v) {
  return add(frame.p,add(mul(frame.dir,u),mul(frame.out,v)))
}

export function footprint(p,dir,width,depth,low,high) {
  const out=[-dir[1],dir[0]]
  const frame={p,dir,out}
  const corners=[[-1,-1],[-1,1],[1,1],[1,-1]].map(([x,z])=>offset(frame,x*width*.5,z*depth*.5))
  return {...frame,width,depth,low,high,corners,
    halfX:(Math.abs(dir[0])*width+Math.abs(out[0])*depth)*.5,
    halfZ:(Math.abs(dir[1])*width+Math.abs(out[1])*depth)*.5}
}

export function overlaps(a,b) {
  if (a.low>=b.high || b.low>=a.high) return false
  const delta=sub(a.p,b.p)
  const radius=(box,axis)=>(Math.abs(dot(box.dir,axis))*box.width+Math.abs(dot(box.out,axis))*box.depth)*.5
  return [a.dir,a.out,b.dir,b.out].every(axis=>Math.abs(dot(delta,axis))<radius(a,axis)+radius(b,axis))
}

export class Reservations {
  items=[]
  claim(box,blocked) {
    if (this.items.some(b=>overlaps(box,b))) return false
    if (blocked && [box.p,...box.corners].some(p=>blocked(p,box.low,box.high))) return false
    this.items.push(box)
    return true
  }
}

export function connect(sockets,{minLength,maxLength,maxRise,facing,blocked,sagRatio=.11,accept}) {
  const pairs=[],used=new Set(),links=[]
  for (const [i,a] of sockets.entries()) {
    for (let j=i+1;j<sockets.length;j++) {
      const b=sockets[j]
      if (a.host===b.host || Math.abs(a.y-b.y)>maxRise) continue
      const dx=a.p[0]-b.p[0],dz=a.p[1]-b.p[1],sq=dx*dx+dz*dz
      if (sq<minLength*minLength||sq>maxLength*maxLength) continue
      const length=Math.sqrt(sq)
      const dir=norm(sub(b.p,a.p))
      if (dot(dir,a.out)<facing || dot(dir,b.out)>-facing) continue
      pairs.push({a,b,length})
    }
  }
  for (const {a,b,length} of pairs.sort((a,b)=>a.length-b.length)) {
    if (used.has(a)||used.has(b)) continue
    const sag=Math.min(length*sagRatio,.55)
    const at=t=>({p:mix(a.p,b.p,t),y:a.y+(b.y-a.y)*t-4*sag*t*(1-t)})
    if (blocked&&divide(0,1,.13/length).some(t=>blocked(at(t),a,b))) continue
    if (accept&&!accept(a,b,at)) continue
    used.add(a)
    used.add(b)
    links.push({a,b,length,at})
  }
  return links
}
