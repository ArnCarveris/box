import {add,sub,mul,dot,norm,distance,intersection,nearest} from './geometry.js'
import {area,contains,rectangle} from './primitives.js'
import {offset} from './layout.js'

const side=v=>[-v[1],v[0]]
const axes=dir=>[dir,side(dir),mul(dir,-1),mul(side(dir),-1)]

export function blockEnvelope(f,o,routes,gaps){
  const manual=()=>({poly:rectangle(f,o.w,o.d,.91),dir:f.dir,owners:[]})
  if(o.fill===false)return manual()
  const roads=[]
  for(const r of routes){
    if(r.rail)continue
    const q=nearest(f.p,r.points),i=q.segment
    if(q.d>110||r.deck(r.stations[i])>3.55)continue
    roads.push({r,d:q.d,dir:norm(sub(r.points[i+1],r.points[i]))})
  }
  roads.sort((a,b)=>a.d-b.d)
  const gap=gaps.find(g=>contains(g.poly,f.p))
  if(!roads.length)return gap??manual()
  const dir=roads[0].dir,frame={p:f.p,dir,out:side(dir)}
  const hits=axes(dir).map(axis=>{
    const end=add(f.p,mul(axis,110))
    let best
    for(const {r} of roads){
      for(let i=1;i<r.points.length;i++){
        const q=intersection(f.p,end,r.points[i-1],r.points[i])
        if(!q||q.t*110>=(best?.d??Infinity))continue
        if(r.deck(r.stations[i-1]+q.s*(r.stations[i]-r.stations[i-1]))>3.55)continue
        best={r,d:q.t*110}
      }
    }
    return best
  })
  const owners=hits.filter(Boolean).map(h=>h.r.id)
  if(owners.length<2&&gap)return gap
  if(!owners.length||owners.length===1&&roads[0].d>32)return manual()
  const limits=axes(dir).map((axis,i)=>{
    if(hits[i])return hits[i].d
    const a=hits[(i+1)%4],b=hits[(i+3)%4]
    if(a&&b){
      const reach=Math.min(...[a,b].map(h=>Math.max(...h.r.points.map(p=>dot(sub(p,f.p),axis)))))
      if(reach>2)return Math.min(reach,110)
    }
    return (i%2?o.d:o.w)*.5
  })
  const [x,z,X,Z]=limits
  const p=offset(frame,(x-X)/2,(z-Z)/2)
  return {dir,poly:rectangle({...frame,p},x+X,z+Z),owners}
}

export function parcels(regions){
  const lines=new Map(),links=regions.map(()=>[]),rim=regions.map(()=>[])
  for(const [i,cell] of regions.entries())for(const [j,a] of cell.entries()){
    const b=cell[(j+1)%cell.length],len=distance(a,b)
    if(len<1e-5)continue
    const dir=norm(sub(b,a)),n=side(dir)
    const sign=dir[0]<-1e-6||Math.abs(dir[0])<=1e-6&&dir[1]<0?-1:1
    const key=[...n,dot(a,n)].map(v=>Math.round(v*sign*1e5)).join(',')
    if(!lines.has(key))lines.set(key,[])
    lines.get(key).push({i,a,b,len,dir})
  }
  for(const edges of lines.values())for(const e of edges){
    let spans=[[0,e.len]]
    for(const t of edges){
      if(t.i===e.i||dot(e.dir,t.dir)>0)continue
      const lo=Math.max(0,dot(sub(t.b,e.a),e.dir)),hi=Math.min(e.len,dot(sub(t.a,e.a),e.dir))
      if(hi-lo<1e-5)continue
      links[e.i].push(t.i)
      spans=spans.flatMap(([u,v])=>[[u,Math.min(v,lo)],[Math.max(u,hi),v]].filter(([x,y])=>y-x>1e-5))
    }
    for(const s of spans)rim[e.i].push(s.map(x=>add(e.a,mul(e.dir,x))))
  }
  const visited=new Set(),out=[]
  for(let i=0;i<regions.length;i++){
    if(visited.has(i))continue
    const ids=new Set([i])
    for(const id of ids){
      visited.add(id)
      for(const n of links[id])ids.add(n)
    }
    const cells=Array.from(ids,id=>regions[id]).sort((a,b)=>area(b)-area(a))
    const boundary=Array.from(ids).flatMap(id=>rim[id])
    out.push({cells,boundary,poly:cells[0],size:cells.reduce((s,p)=>s+area(p),0)})
  }
  return out.sort((a,b)=>b.size-a.size)
}

export function fits(zone,p,r){
  if(!zone.cells.some(c=>contains(c,p)))return false
  for(const [a,b] of zone.boundary){
    const dx=b[0]-a[0],dz=b[1]-a[1],x=p[0]-a[0],z=p[1]-a[1]
    const k=Math.min(1,Math.max(0,(x*dx+z*dz)/(dx*dx+dz*dz)))
    if((x-k*dx)**2+(z-k*dz)**2<r*r)return false
  }
  return true
}
