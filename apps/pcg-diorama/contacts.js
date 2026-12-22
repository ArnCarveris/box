import {ease,heightAt,widthAt} from './profiles.js'
import {add,archProfile,atStation,clamp,distance,dot,intersection,mul,nearest,norm,sub} from './geometry.js'
import {divide,freeIntervals} from './layout.js'
import {faceAt,faces,inside,solidAt} from './surfaces.js'

export const contactRules={
  corbel:['Corbelled turret','Raised tower anchors to a façade'],
  seam:['Shared corner','Intersecting façades finish at a joint'],
  abutment:['Wall abutment','Stone courses tie into a building'],
  fenceJoint:['Fence joint','Rails stop at a masonry pier'],
  waterArch:['Water arch','A river passes under a wall'],
  rubble:['Rubble wall','Low, narrow wall gains rough courses'],
  castleWall:['Castle wall','Tall, thick wall gains battlements']
}

export const wallHeight=heightAt
export function wallStyle(b,s=0) {
  if (heightAt(b,s)<=1.18&&widthAt(b,s)<=.62) return 'rubble'
  if (heightAt(b,s)>=2.85&&widthAt(b,s)>=.68) return 'castleWall'
  return 'masonry'
}

export function battlementScale(b,s) {
  if (wallStyle(b,s)!=='castleWall') return 0
  return b.heights?ease((heightAt(b,s)-2.85)/.45):1
}

export function wallCrest(b,s=0) {
  return heightAt(b,s)+.17+.51*battlementScale(b,s)
}

function finishes(wall) {
  const stops=[0,wall.length]
  if (wall.heights) for (const [i,a] of wall.knots.slice(0,-1).entries()) {
    const b=wall.knots[i+1],y=heightAt(wall,a),z=heightAt(wall,b)
    for (const h of [1.18,2.85]) {
      if (h<Math.min(y,z)||h>Math.max(y,z)||y===z) continue
      let lo=a,hi=b
      for (let j=0;j<16;j++) {
        const mid=(lo+hi)*.5
        if ((heightAt(wall,mid)<h)===(y<z)) lo=mid
        else hi=mid
      }
      stops.push((lo+hi)*.5)
    }
  }
  const runs=[]
  stops.sort((a,b)=>a-b)
  for (let i=1;i<stops.length;i++) {
    const a=stops[i-1],b=stops[i],style=wallStyle(wall,(a+b)*.5)
    if (b-a<.001) continue
    if (runs.at(-1)?.style===style) runs.at(-1).end=b
    else runs.push({start:a,end:b,style})
  }
  return runs
}

export function signedRuns(curve,field,spacing=.12) {
  const value=s=>field(atStation(curve,s).p)
  const stops=divide(0,curve.length,spacing),spans=[]
  let start=value(0)<=0?0:null
  for (let i=1;i<stops.length;i++) {
    const inside=value(stops[i])<=0
    if (inside===(start!==null)) continue
    let a=stops[i-1],b=stops[i]
    for (let k=0;k<12;k++) {
      const m=(a+b)*.5
      if ((value(m)<=0)===inside) b=m
      else a=m
    }
    const s=(a+b)*.5
    if (inside) start=s
    else {
      spans.push([start,s])
      start=null
    }
  }
  if (start!==null) spans.push([start,curve.length])
  return spans
}

export function boundaryHits(curve,f) {
  const hits=[]
  for (let i=1;i<curve.points.length;i++) {
    for (let j=1;j<f.points.length;j++) {
      const q=intersection(curve.points[i-1],curve.points[i],f.points[j-1],f.points[j])
      if (!q||hits.some(t=>distance(t.p,q.p)<.005)) continue
      const station=curve.stations[i-1]+q.t*(curve.stations[i]-curve.stations[i-1])
      const u=f.stations[j-1]+q.s*(f.stations[j]-f.stations[j-1])
      hits.push({p:q.p,station,u})
    }
  }
  return hits
}

function crossingCandidates(barrier,paths,rivers,ground) {
  const candidates=[]
  for (const path of paths) {
    for (const hit of boundaryHits(barrier,path)) {
      const dir=atStation(barrier,hit.station).dir,pathDir=atStation(path,hit.u).dir
      const angle=Math.abs(dir[0]*pathDir[1]-dir[1]*pathDir[0])
      const across=barrier.type==='wall'?widthAt(barrier,hit.station)*Math.abs(dot(dir,pathDir)):0
      const width=clamp((path.width+across)/Math.max(.62,angle)+.14,.63,4.8)
      candidates.push({left:Math.max(0,hit.station-width*.5),right:Math.min(barrier.length,hit.station+width*.5),pathDir,id:path.id,path:true})
    }
  }
  if (barrier.type==='wall') for (const river of rivers) {
    const runs=signedRuns(barrier,p=>ground(p)>.05?1:nearest(p,river.points).d-river.width*.5)
    for (const [a,b] of runs) {
      const {p,dir}=atStation(barrier,(a+b)*.5)
      const k=nearest(p,river.points).segment
      const pathDir=norm(sub(river.points[k+1],river.points[k]))
      const cosine=Math.abs(dot(dir,pathDir))
      const extra=.14+widthAt(barrier,(a+b)*.5)*.5*cosine/Math.max(.4,Math.sqrt(1-cosine*cosine))
      candidates.push({left:Math.max(0,a-extra),right:Math.min(barrier.length,b+extra),pathDir,id:river.id,river:true})
    }
  }
  return candidates
}

export function resolveGaps(barrier,paths,rivers,ground,water,note) {
  const candidates=crossingCandidates(barrier,paths,rivers,ground)
  const intervals=[],isWall=barrier.type==='wall'
  candidates.sort((a,b)=>a.left-b.left||a.id-b.id)
  const minimumPier=isWall?.62:.23
  for (const candidate of candidates) {
    const last=intervals.at(-1)
    if (last&&candidate.left-last.right<minimumPier) {
      last.right=Math.max(last.right,candidate.right)
      last.sources.add(candidate.id)
      last.path||=candidate.path
      last.river||=candidate.river
    } else intervals.push({...candidate,sources:new Set([candidate.id])})
  }
  const gaps=[]
  for (const interval of intervals) {
    const station=(interval.left+interval.right)*.5,width=interval.right-interval.left
    if (width<.28) continue
    const {p,dir}=atStation(barrier,station),y=ground(p)
    const rise=Math.min(width*.5,interval.path?1.22:1.05)
    const spring=interval.path?1.18:clamp(wallHeight(barrier,station)*.29,.26,.85)
    const gap={...interval,barrier,p,dir,width,y,station,arch:archProfile(width,y,spring+rise,rise)}
    gaps.push(gap)
    if (interval.river) note('waterArch',p,y+spring,barrier.id).facing=[-dir[1],dir[0]]
    if (!interval.path) continue
    const event=note(isWall?'arch':'gate',p,y+(isWall?1.6:.9),barrier.id)
    if (isWall) {
      event.facing=[-dir[1],dir[0]]
      note('archWidth',p,y+spring+rise,barrier.id).facing=event.facing
    }
    else if (!water(add(p,mul(dir,width*.8+.55)))) note('gateClutter',add(p,mul(dir,width*.8+.55)),y+.5,barrier.id)
  }
  return gaps
}

export function contacts(d,note) {
  const {houses,barriers,ground,gaps,joins}=d
  const walls=barriers.filter(b=>b.type==='wall')
  const seams=[],abutments=[],corbels=[]
  const outlines=new Map(houses.map(h=>[h,faces(h)]))
  for (const {a,b} of joins) {
    for (const f of outlines.get(a)) for (const g of outlines.get(b)) {
      for (const hit of boundaryHits(f,g)) {
        const {p,station,u}=hit,low=Math.max(a.y,b.y),high=Math.min(a.y+a.h,b.y+b.h)
        if (high-low<.24||seams.some(s=>distance(s.p,p)<.15)) continue
        const fa=faceAt(f,station),fb=faceAt(g,u)
        if (Math.abs(dot(fa.out,fb.out))>.98) continue
        const out=norm(add(fa.out,fb.out))
        const q=add(p,mul(out,.18))
        if (houses.some(h=>solidAt(h,q,low+.1))) continue
        const seam={a,b,p,out,low,high,ends:[{h:a,f,u:station},{h:b,f:g,u}]}
        seams.push(seam)
        note('seam',q,(low+high)*.5,a.id).facing=out
      }
    }
  }
  for (const h of d.supports) {
    if (h.type!=='tower'||h.gallery) continue
    const base=outlines.get(h).flatMap(f=>divide(0,f.len,.17).map(s=>faceAt(f,s).p))
    let host=null,coverage=0
    for (const b of houses) {
      if (h===b||b.y>=h.y-.24||b.y+b.h<=h.y+.18) continue
      const n=base.filter(p=>inside(b,p)).length
      if (n>coverage&&n<base.length) { host=b;coverage=n }
    }
    if (!host) continue
    const center=[h.x,h.z]
    const anchor=outlines.get(host).map(f=>nearest(center,f.points)).sort((a,b)=>a.d-b.d)[0].p
    const drop=Math.min(h.y-Math.max(ground(center),host.y)-.05,h.w*.68)
    if (drop<.32) continue
    const tip=inside(host,center)?center:anchor
    corbels.push({h,host,tip,drop})
    note('corbel',center,h.y-drop*.49,h.id).facing=norm(sub(center,[host.x,host.z]))
  }
  for (const wall of walls) {
    wall.style=wallStyle(wall)
    wall.finishes=finishes(wall)
    for (const {start,end,style} of wall.finishes) if (style!=='masonry') {
      const s=(start+end)*.5,{p,dir}=atStation(wall,s)
      note(style,p,ground(p)+wallHeight(wall,s)*.64,wall.id).facing=[-dir[1],dir[0]]
    }
    wall.hosts=[]
    for (const h of houses) {
      let touches=inside(h,wall.points[0],widthAt(wall,0)*.5)
      for (const f of outlines.get(h)) {
        const hits=boundaryHits(wall,f)
        for (const i of wall.closed?[]:[0,wall.points.length-1]) {
          const q=nearest(wall.points[i],f.points)
          if (q.d>.13||hits.some(hit=>distance(hit.p,q.p)<.16)) continue
          hits.push({p:q.p,u:f.stations[q.segment]+q.t*(f.stations[q.segment+1]-f.stations[q.segment]),station:wall.stations[i]})
        }
        for (const {p,u,station} of hits) {
          touches=true
          const low=Math.max(ground(p),h.y),high=Math.min(ground(p)+wallHeight(wall,station)+.22,h.y+h.h)
          const frame=faceAt(f,u)
          const alignment=Math.abs(dot(frame.out,atStation(wall,station).dir))
          if (high-low<.22||alignment<.25||abutments.some(s=>distance(p,s.p)<.22)) continue
          const width=widthAt(wall,station)/alignment+.32
          abutments.push({h,f,u,p,wall,low,high,width,frame})
          note('abutment',p,(low+high)*.5,wall.id).facing=norm(add(frame.out,frame.dir))
        }
      }
      if (touches) wall.hosts.push(h)
    }
  }
  const fenceJoints=[]
  for (const fence of barriers.filter(b=>b.type==='fence')) {
    const blocked=gaps.filter(g=>g.barrier===fence).map(g=>[g.left,g.right])
    for (const wall of walls) {
      const runs=signedRuns(fence,p=>{
        const {segment:i,t,d}=nearest(p,wall.points)
        const s=wall.stations[i]+t*(wall.stations[i+1]-wall.stations[i])
        return d-widthAt(wall,s)*.5-.085
      })
      for (const [a,b] of runs) {
        const p=atStation(fence,(a+b)*.5).p
        const q=nearest(p,wall.points)
        const s=wall.stations[q.segment]+q.t*(wall.stations[q.segment+1]-wall.stations[q.segment])
        const {dir}=atStation(wall,s)
        blocked.push([a,b])
        if (gaps.some(g=>g.barrier===wall&&Math.abs(g.station-s)<g.width*.5+.29)) continue
        if (fenceJoints.some(j=>distance(j.p,q.p)<.36)) continue
        fenceJoints.push({fence,wall,p:q.p,dir,station:s,fenceStation:(a+b)*.5})
        note('fenceJoint',q.p,ground(q.p)+1,fence.id).facing=norm(add(dir,[-dir[1],dir[0]]))
      }
    }
    fence.runs=freeIntervals(0,fence.length,blocked,.1)
  }
  return {seams,abutments,corbels,fenceJoints}
}

export function facadeContacts(d,h,f) {
  const neighbors=d.joins.flatMap(({a,b})=>a===h?[b]:b===h?[a]:[])
  const piers=d.abutments.filter(j=>j.h===h&&j.f.side===f.side)
  const supports=d.corbels.filter(j=>j.host===h)
  return (low,high)=>{
    const spans=[]
    for (const other of neighbors) {
      if (other.y>high) continue
      spans.push(...signedRuns(f,p=>solidAt(other,p,low,high,.01)?-1:1))
    }
    for (const j of supports) {
      if (low>j.h.y||high<j.h.y-j.drop) continue
      spans.push(...signedRuns(f,p=>inside(j.h,p,.1)?-1:1))
    }
    for (const j of piers) {
      if (low>j.high||high<j.low) continue
      for (const shift of f.closed?[-f.len,0,f.len]:[0]) {
        spans.push([j.u+shift-j.width*.5,j.u+shift+j.width*.5])
      }
    }
    return spans
  }
}

export function barrierContains(b,gaps,s,y,base) {
  let top=base+(b.type==='wall'?wallCrest(b,s):heightAt(b,s)+.14)
  for (const g of gaps) {
    if (g.barrier.id!==b.id) continue
    const x=Math.abs(s-g.station)
    const {radius,rise,spring,base:floor}=g.arch
    if (x>radius+.3) continue
    if (b.type==='fence') return x>=radius-.1&&y>=base&&y<=base+heightAt(b,s)+.24
    const profile=r=>floor+spring+(rise+r)*Math.sqrt(Math.max(0,1-(x/(radius+r))**2))
    if (x<radius&&y>=floor&&y<profile(0)) return false
    top=Math.max(top,profile(.24))
  }
  return y>=base&&y<=top
}
