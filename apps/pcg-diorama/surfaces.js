import {area,intersect,orient,contours} from './primitives.js'
import {add, atStation, distance, mul, nearest, norm, point2, point3, sub} from './geometry.js'

export const radians=degrees=>degrees*Math.PI/180

export function rotate([x,z],angle) {
  const c=Math.cos(angle),s=Math.sin(angle)
  return [x*c-z*s,x*s+z*c]
}

export const housePoint=(h,p)=>add([h.x,h.z],rotate(p,radians(h.rotation??0)))
export const houseLocal=(h,p)=>rotate(sub(p,[h.x,h.z]),-radians(h.rotation??0))

export const roundSides=32
export const isBuilding=o=>o.type==='house'||o.type==='tower'
export const isRound=h=>h.type==='tower'&&h.shape==='round'
export const hasRoof=h=>h.roof!==false

function roundEdge(i,radius) {
  const angle=Math.PI*.5-i*Math.PI*2/roundSides
  return [Math.cos(angle)*radius,Math.sin(angle)*radius]
}

function roundRadius([x,z]) {
  const step=Math.PI*2/roundSides
  const angle=(Math.floor(Math.atan2(z,x)/step)+.5)*step
  return (x*Math.cos(angle)+z*Math.sin(angle))/Math.cos(step*.5)
}

function facade(points,side,closed=false) {
  const stations=[0]
  for (let i=1;i<points.length;i++) stations.push(stations.at(-1)+distance(points[i-1],points[i]))
  const length=stations.at(-1)
  const f={a:points[0],b:points.at(-1),points,stations,length,len:length,side,closed}
  return {...f,...faceAt(f,length*.5)}
}

export function faces(h) {
  if (isRound(h)) {
    return [facade(Array.from({length:roundSides+1},(_,i)=>housePoint(h,roundEdge(i,h.w/2))),0,true)]
  }
  const [a,b,c,d]=[[-h.w/2,h.d/2],[h.w/2,h.d/2],[h.w/2,-h.d/2],[-h.w/2,-h.d/2]].map(p=>housePoint(h,p))
  return [[a,b],[b,c],[c,d],[d,a]].map((points,side)=>facade(points,side))
}

export function faceAt(f,u) {
  if (!f.closed) {
    const dir=norm(sub(f.b,f.a))
    return {p:add(f.a,mul(dir,u)),dir,out:[-dir[1],dir[0]]}
  }
  const s=((u%f.len)+f.len)%f.len
  const {p,dir}=atStation(f,s)
  return {p,dir,out:[-dir[1],dir[0]]}
}

export function faceDistance(f,a,b) {
  const d=Math.abs(a-b)
  return f.closed?Math.min(d,f.len-d):d
}

export function inside(h,p,pad=0) {
  const local=houseLocal(h,p)
  return isRound(h)?roundRadius(local)<h.w/2+pad:
    Math.abs(local[0])<h.w/2+pad && Math.abs(local[1])<h.d/2+pad
}

export const galleryHeight=h=>h.type==='tower'&&h.gallery&&hasRoof(h)?1.65:0
export const floors=h=>Math.max(1,Math.floor((h.h+.45)/2.35))
export const floorHeight=h=>h.h/floors(h)

export function solidAt(h,p,low,high=low,pad=0) {
  if (high<h.y || !inside(h,p,pad)) return false
  const gallery=galleryHeight(h)
  if (gallery && low>h.y+h.h && high<h.y+h.h+gallery) return false
  return low<roofHeight(h,p)-.002
}

const roofOverhang=.23

export function roofSurface(h) {
  const halfWidth=h.w/2+roofOverhang,halfDepth=h.d/2+roofOverhang
  const kind=!hasRoof(h)?0:isRound(h)?2:h.type==='tower'?3:1
  return {center:[h.x,h.z],halfWidth:kind?halfWidth:h.w/2,halfDepth:kind?halfDepth:h.d/2,
    xAxis:rotate([1,0],radians(h.rotation??0)),flare:!!h.flare&&kind>=2,gallery:galleryHeight(h),ridge:h.y+h.h+galleryHeight(h)+(kind?h.pitch:0),
    pitch:kind?h.pitch*halfDepth/(h.d/2):0,kind,round:isRound(h),base:h.y,wallTop:h.y+h.h,id:h.id}
}

export function roofRun(roof,local) {
  if (roof.kind===2) return roundRadius(local)/roof.halfWidth
  const depth=Math.abs(local[1])/roof.halfDepth
  return roof.kind===3?Math.max(depth,Math.abs(local[0])/roof.halfWidth):depth
}

function slope(run) {
  const v=Math.min(1,run)
  const lo=Math.floor(v*6)/6,hi=lo+1/6
  return run+.68*(lo*(1-lo)+(v-lo)*(1-lo-hi))
}

export function roofHeight(h,p) {
  const roof=roofSurface(h)
  const run=roofRun(roof,houseLocal(h,p))
  if (!roof.flare) return roof.ridge-roof.pitch*run
  const wall=h.w*.5/roof.halfWidth
  return roof.ridge-h.pitch*slope(run)/slope(wall)
}

export function outline(h,width,depth) {
  const points=isRound(h)?Array.from({length:roundSides},(_,i)=>roundEdge(-i,width)):
    [[-width,-depth],[width,-depth],[width,depth],[-width,depth]]
  return points.map(p=>housePoint(h,p))
}

export function roofFacets(h) {
  const roof=roofSurface(h)
  if (!roof.kind) return []
  const {halfWidth:w,halfDepth:d,ridge,pitch}=roof
  const eave=ridge-pitch
  if (roof.kind===1) {
    const pos=(x,z,y)=>point3(housePoint(h,[x,z]),y)
    return [-d,d].map(z=>[pos(-w,z,eave),pos(w,z,eave),pos(w,0,ridge),pos(-w,0,ridge)])
  }
  if (roof.flare) {
    const facets=[]
    const band=t=>outline(h,w*t,d*t).map(p=>point3(p,ridge-h.pitch*slope(t)/slope(h.w*.5/w)))
    let ring=band(1)
    for (let k=5;k>=0;k--) {
      const inner=band(k/6)
      for (let i=0;i<ring.length;i++) {
        const j=(i+1)%ring.length
        facets.push(k?[ring[j],ring[i],inner[i],inner[j]]:[ring[j],ring[i],inner[i]])
      }
      ring=inner
    }
    return facets
  }
  const ring=outline(h,w,d)
  return ring.map((p,i)=>[point3(ring[(i+1)%ring.length],eave),point3(p,eave),[h.x,ridge,h.z]])
}

export function changeTowerShape(h,shape,scene) {
  if (h.shape===shape) return
  const old=faces(h)
  h.shape=shape
  const updated=faces(h)
  for (const a of scene.filter(a=>a.host===h.id&&!a.roofUV&&(a.type==='door'||a.type==='window'))) {
    const f=old[a.side]
    const point=faceAt(f,a.u*f.len).p
    let best=null
    for (const next of updated) {
      const q=nearest(point,next.points)
      if (best && best.d<=q.d) continue
      const start=next.stations[q.segment],end=next.stations[q.segment+1]
      best={d:q.d,side:next.side,u:(start+q.t*(end-start))/next.len}
    }
    a.side=best.side
    a.u=best.u
  }
}

export function roofOverlap(a,b) {
  const r=roofSurface(a),q=roofSurface(b)
  const poly=intersect(outline(a,r.halfWidth,r.halfDepth),outline(b,q.halfWidth,q.halfDepth))
  return area(poly)>.00005?poly:null
}

export function roofContours(a,b){
  const cells=h=>roofFacets(h).map(f=>orient(f.map(point2)))
  return contours(cells(a),cells(b),p=>roofHeight(a,p)-roofHeight(b,p))
}
