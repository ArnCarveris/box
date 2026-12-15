import {add,sub,mul,mix,distance,point3,joinOffset} from './geometry.js'
import {offset} from './layout.js'

const cross=(a,b)=>a[0]*b[1]-a[1]*b[0]
const next=(poly,i)=>poly[(i+1)%poly.length]
export const area=poly=>poly.reduce((s,p,i)=>s+cross(p,next(poly,i)),0)/2
export const centroid=poly=>mul(poly.reduce(add,[0,0]),1/poly.length)
export const orient=poly=>area(poly)<0?poly.slice().reverse():poly
export const disk=(p,r,n=20)=>Array.from({length:n},(_,i)=>add(p,mul([Math.cos(2*Math.PI*i/n),Math.sin(2*Math.PI*i/n)],r)))
export function rectangle(f,w,d,chamfer=0) {
  const x=w/2,z=d/2,c=Math.min(x*.96,z*.96,chamfer)
  return (c?[[-x+c,-z],[x-c,-z],[x,-z+c],[x,z-c],[x-c,z],[-x+c,z],[-x,z-c],[-x,-z+c]]:[[-x,-z],[x,-z],[x,z],[-x,z]]).map(([u,v])=>offset(f,u,v))
}
export function contains(poly,p,margin=0) {
  for(let i=0;i<poly.length;i++){
    const a=poly[i],b=next(poly,i),x=b[0]-a[0],z=b[1]-a[1]
    const edge=margin?margin*Math.sqrt(x*x+z*z):0
    if(x*(p[1]-a[1])-z*(p[0]-a[0])<edge-1e-7)return false
  }
  return poly.length>=3
}
function split(poly,a,b,inset=0) {
  const inside=[],outside=[],v=sub(b,a),h=inset*distance(a,b)
  const test=p=>cross(v,sub(p,a))-h
  for(let i=0;i<poly.length;i++){
    const p=poly[i],q=next(poly,i),u=test(p),w=test(q)
    if(u>=-1e-8)inside.push(p)
    if(u<=1e-8)outside.push(p)
    if(u*w<0&&Math.min(Math.abs(u),Math.abs(w))>1e-8){
      const hit=mix(p,q,u/(u-w))
      inside.push(hit)
      outside.push(hit)
    }
  }
  return [inside,outside]
}
export function intersect(poly,mask,margin=0){
  let out=poly
  for(let i=0;i<mask.length&&out.length;i++)out=split(out,mask[i],next(mask,i),margin)[0]
  return out
}
export const inset=(poly,r)=>intersect(poly,poly,r)
export function contours(a,b,field){
  const segments=[]
  for(const f of a)for(const g of b){
    const cell=intersect(f,g)
    if(area(cell)<1e-6)continue
    const values=cell.map(field).map(v=>Math.abs(v)<1e-6?0:v)
    if(values.every(v=>!v))continue
    const hits=[]
    for(const [i,p] of cell.entries()){
      const u=values[i],v=next(values,i)
      if(!u)hits.push(p)
      if(u*v<0)hits.push(mix(p,next(cell,i),u/(u-v)))
    }
    if(hits.length>=2&&distance(hits[0],hits.at(-1))>.001)segments.push([hits[0],hits.at(-1)])
  }
  return segments
}
export function subtract(poly,mask){
  let inner=poly
  const rest=[]
  for(let i=0;i<mask.length;i++){
    const [a,b]=split(inner,mask[i],next(mask,i))
    if(area(a)<1e-6)return [poly]
    if(area(b)>1e-6)rest.push(b)
    inner=a
  }
  return rest
}
export function loft(m,rings,c,mat=0,cap=true){
  for(let j=1;j<rings.length;j++){
    const a=rings[j-1],b=rings[j]
    for(let i=0;i<a.length;i++)m.quad(a[i],b[i],next(b,i),next(a,i),c,mat)
  }
  if(cap)for(const [j,r] of [rings[0],rings.at(-1)].entries()){
    for(let i=1;i<r.length-1;i++)m.tri(r[0],r[i+j],r[i+1-j],c,mat)
  }
}
export function extrude(m,poly,base,height,c,mat=0,bevel=0){
  if(poly.length<3)return
  const level=(points,h)=>points.map(p=>point3(p,h))
  const r=Math.min(height*.45,bevel),top=r?inset(poly,r):poly
  const rings=[level(poly,base)]
  if(r&&top.length===poly.length&&area(top)>.0001){
    rings.push(level(poly,base+height-r),level(top,base+height))
  }else rings.push(level(poly,base+height))
  loft(m,rings,c,mat)
}
export function sweep(m,path,profile,c,mat=0,warp=p=>p){
  const line=path.map(p=>[p[0],p[2]])
  const rings=path.map((p,i)=>{
    const axis=joinOffset(line,i,1)
    return profile(i/(path.length-1),i).map(([x,y])=>warp([p[0]+axis[0]*x,p[1]+y,p[2]+axis[1]*x],i))
  })
  loft(m,rings,c,mat)
}
export function patch(m,at,cols,rows,c,mat,uv=(u,v)=>[u,v]){
  for(let x=0;x<cols;x++)for(let y=0;y<rows;y++){
    const q=[[x,y],[x+1,y],[x+1,y+1],[x,y+1]].map(([a,b])=>[a/cols,b/rows])
    m.quad(...q.map(([u,v])=>at(u,v)),c,mat,m.clip,q.map(([u,v])=>uv(u,v)))
  }
}
export function boundsOf(poly){
  const xs=poly.map(v=>v[0]),zs=poly.map(v=>v[1])
  return [Math.min(...xs),Math.min(...zs),Math.max(...xs),Math.max(...zs)]
}
function outsideBounds(poly,[x,z,X,Z]){
  let left=true,right=true,above=true,below=true
  for(const p of poly){
    if(p[0]>x)left=false
    if(p[0]<X)right=false
    if(p[1]>z)above=false
    if(p[1]<Z)below=false
    if(!left&&!right&&!above&&!below)return false
  }
  return true
}
export class Space {
  cells=new Map()
  records=[]
  keys(poly){
    const [x,z,X,Z]=boundsOf(poly).map(v=>Math.floor(v/16)),keys=[]
    for(let i=x;i<=X;i++)for(let j=z;j<=Z;j++)keys.push(i+','+j)
    return keys
  }
  reserve(id,kind,poly,low,high,owners){
    const record={id,kind,poly:orient(poly),low,high,owners,bounds:boundsOf(poly)}
    for(const k of this.keys(poly)){
      if(!this.cells.has(k))this.cells.set(k,[])
      this.cells.get(k).push(record)
    }
    this.records.push(record)
    return record
  }
  query(poly,low,high){
    const candidates=new Set()
    for(const k of this.keys(poly))for(const r of this.cells.get(k)??[])if(r.low<high&&r.high>low)candidates.add(r)
    const [a,b,c,d]=boundsOf(poly)
    return [...candidates].filter(r=>{
      const [x,z,X,Z]=r.bounds
      return x<c&&X>a&&z<d&&Z>b
    })
  }
  available(poly,low,high){
    let regions=[poly]
    const blockers=[]
    for(const r of this.query(poly,low,high)){
      regions=regions.flatMap(p=>{
        if(outsideBounds(p,r.bounds))return [p]
        const pieces=subtract(p,r.poly)
        if(pieces[0]!==p)blockers.push(r)
        return pieces
      })
      if(!regions.length)break
    }
    return {regions,blockers:[...new Set(blockers)]}
  }
}
