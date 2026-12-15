import {widthAt} from './profiles.js'
import {facadeContacts,wallCrest} from './contacts.js'
import {add, clamp, distance, dot, mix, mul, nearest, norm, sub} from './geometry.js'
import {connect, divide, footprint, freeIntervals, offset, Reservations} from './layout.js'
import {faceAt, faceDistance, faces, floorHeight, floors, galleryHeight, hasRoof, houseLocal, housePoint, isRound, radians, roofHeight, rotate, solidAt} from './surfaces.js'

export const architectureRules={
  dormer:['Dormer','Window meets a roof slope'],
  balcony:['Wraparound balcony','Upper door meets an exposed edge'],
  lookout:['Open gallery','Columns lift a roof above its deck'],
  crown:['Tower crown','Tall tower gains a battlement ring'],
  bays:['Window bays','Open wall spans accept repeated windows'],
  gable:['Attic window','A gable has enough headroom'],
  lancet:['Pointed arch','Tower window gains stone tracery'],
  frame:['Half timbering','Beams fit around openings'],
  shutters:['Shutters','Window has room on both sides'],
  banner:['Hanging banner','Tall wall has an unused bay'],
  bunting:['Bunting','High windows face across a gap'],
  market:['Market stall','Door has a clear frontage'],
  rooftop:['Roof supports','Raised structure meets a roof']
}

function dormerAt(h,a) {
  const [x,z]=[a.roofUV[0]*h.w*.5,a.roofUV[1]*h.d*.5]
  const radial=isRound(h),pyramid=h.type==='tower'&&!radial
  const normal=radial&&Math.hypot(x,z)>.001?norm([x,z]):
    pyramid&&Math.abs(x)>Math.abs(z)?[Math.sign(x),0]:[0,Math.sign(z)||1]
  const tangent=[normal[1],-normal[0]]
  const slope=h.pitch/(h.d*.5),size=Math.min(1,h.pitch/1.2,h.w/2.35)
  const width=clamp(a.width??.84,.5,Math.min(1.55,h.w*.4))*size
  const height=size*.82,depth=Math.min(h.d*.36,height/(slope+.2))
  const run=clamp(dot(normal,[x,z])+depth*.4,depth+.14,h.d*.5-.03)
  const limit=Math.max(0,(pyramid?run-depth*.7:h.w*.5)-width*.5-.13)
  const along=radial?0:clamp(dot(tangent,[x,z]),-limit,limit)
  const p=housePoint(h,add(mul(normal,run),mul(tangent,along)))
  const angle=radians(h.rotation??0),dir=rotate(tangent,angle),out=rotate(normal,angle)
  const y=roofHeight(h,p)
  const center=add(p,mul(out,-depth*.5))
  return {h,id:a.id,p,dir,out,y,width,height,depth,local:houseLocal(h,center),tangent,center}
}

export function aperture(o) {
  const bottom=o.kind==='door'||o.kind==='grate'?o.y:o.y-o.height*.5
  return [bottom,bottom+o.height]
}

function around(f,u,w) {
  return (f.closed?[-f.len,0,f.len]:[0]).map(s=>[u+s-w*.5,u+s+w*.5])
}

function clearBays(f,openings,low,high,padding=.14) {
  const blocked=f.obstructions(low,high)
  for (const o of openings) {
    const [a,b]=aperture(o)
    if (b+.12<low || a-.12>high) continue
    blocked.push(...around(f,o.u,o.w+2*padding))
  }
  return freeIntervals(0,f.len,blocked,.08)
}

function frameFacade(h,f,wall) {
  const beams=[]
  const story=floorHeight(h)
  for (let i=0;i<=floors(h);i++) {
    const y=clamp(h.y+i*story,h.y+.1,h.y+h.h-.08)
    for (const [a,b] of clearBays(f,wall,y-.08,y+.08,.1)) beams.push([a,y,b,y,.105])
    if (i===floors(h)) break
    const lo=h.y+i*story+.11,hi=h.y+(i+1)*story-.1
    for (const [a,b] of clearBays(f,wall,lo,hi,.18)) {
      const studs=divide(a,b,1.62)
      for (const u of studs) {
        if (u>.2&&u<f.len-.2) beams.push([u,lo,u,hi,.078])
      }
      for (let j=1;j<studs.length;j++) {
        const x=studs[j-1],z=studs[j]
        if (z-x<.73) continue
        const left=x+z<f.len
        beams.push([left?x:z,lo,left?z:x,lo+(hi-lo)*.72,.065])
      }
    }
  }
  const {obstructions,...frame}=f
  return {h,f:frame,beams}
}

function rim(h,depth) {
  const ring=[]
  for (const f of faces(h)) {
    const n=f.closed?f.points.length-1:Math.ceil(f.len/.36)
    for (let i=0;i<n;i++) {
      const {p,out,dir}=faceAt(f,i*f.len/n)
      const shift=f.closed?mul(norm(sub(p,[h.x,h.z])),depth):add(mul(out,depth),mul(dir,depth*(2*i/n-1)))
      ring.push({inner:p,outer:add(p,shift)})
    }
  }
  return ring
}

function terrace(o,blocked) {
  const {h,y,p}=o, ring=rim(h,.84),n=ring.length
  const edges=ring.map((a,i)=>{
    const b=ring[(i+1)%n]
    const clear=[a,b].every(q=>![.05,.5,1].some(t=>blocked(mix(q.inner,q.outer,t),y-.14,y+1.6)))
    return {a,b,clear}
  })
  let start=0
  for (let i=1;i<n;i++) if (distance(p,ring[i].inner)<distance(p,ring[start].inner)) start=i
  if (!edges[start].clear) return null
  const run=[edges[start]]
  for (let i=1;i<n&&edges[(start+i)%n].clear;i++) run.push(edges[(start+i)%n])
  for (let i=1;run.length<n&&edges[(start+n-i)%n].clear;i++) run.unshift(edges[(start+n-i)%n])
  if (run.length<3) return null
  return {h,y,edges:run,closed:run.length===n,sources:o.sources}
}

export function architecture(scene,d,open,note) {
  const {houses,openings,paths,barriers,chimneys,ground,water,decorations}=d
  const dormers=[],frames=[],terraces=[],banners=[],crowns=[],landings=[]
  const occupied=new Reservations()
  const obstruction=host=>(p,low,high)=>houses.some(h=>h!==host&&solidAt(h,p,low,high,.06))
  const street=(p,r)=>water(p)||[...paths,...barriers].some(s=>nearest(p,s.points).d<s.width*.5+r)
  for (const ch of chimneys) {
    const y=roofHeight(ch.h,ch.p)
    occupied.items.push(footprint(ch.p,rotate([1,0],radians(ch.h.rotation??0)),ch.w+.13,ch.w+.13,y-.5,y+ch.height+.6))
  }
  for (const a of scene.filter(a=>a.type==='window'&&a.roofUV).sort((a,b)=>a.id-b.id)) {
    const h=houses.find(h=>h.id===a.host)
    if (!h||!hasRoof(h)) continue
    const o=dormerAt(h,a)
    const box=footprint(o.center,o.dir,o.width+.18,o.depth+.16,o.y-.12,o.y+o.height+.18)
    if (!occupied.claim(box,obstruction(h))) continue
    dormers.push(o)
    note('dormer',o.p,o.y+o.height*.5,a.id)
  }

  for (const h of houses) {
    const masonry=h.masonry||h.type==='tower'&&(!h.timber||isRound(h))
    const top=h.y+h.h,story=floorHeight(h),blocked=obstruction(h)
    if (h.type==='tower'&&hasRoof(h)&&(masonry&&h.h>=4.65||galleryHeight(h))) {
      const openAir=galleryHeight(h)>0
      const entries=[]
      if (openAir&&h.h<1.35&&top-ground([h.x,h.z])<=1.5) {
        for (const f of faces(h)) {
          for (const path of paths) {
            for (const end of [path.points[0],path.points.at(-1)]) {
              const q=nearest(end,f.points)
              if (q.d>path.width*.5) continue
              const u=f.stations[q.segment]+q.t*(f.stations[q.segment+1]-f.stations[q.segment])
              const {p,out}=faceAt(f,u),width=path.width+.17,low=ground(p)
              if (top<=low||entries.some(e=>distance(e.p,p)<width)) continue
              entries.push({p,width})
              d.steps.push({p,dir:out,width,low,high:top,travel:.99,entrance:true,owner:path.id})
              note('entranceSteps',p,top+.15,h.id)
            }
          }
        }
      }
      crowns.push({h,ring:rim(h,.25),openAir,entries})
      note(openAir?'lookout':'crown',[h.x,h.z],top+.25,h.id)
    }
    for (const f of faces(h)) {
      f.obstructions=facadeContacts(d,h,f)
      const wall=openings.filter(o=>o.h===h&&o.side===f.side)
      if (h.bays&&h.h>=1.35) {
        const count=Math.max(1,Math.round(f.len/2.1))
        for (let i=0;i<floors(h);i++) {
          const y=h.y+story*(i+.55),height=Math.min(h.type==='tower'?1.23:1.03,story*.55)
          const available=clearBays(f,[],y-height*.5-.22,y+height*.5)
          for (let j=0;j<count;j++) {
            const u=(j+.5)*f.len/count
            if (!available.some(([a,b])=>a<=u-.54&&u+.54<=b)) continue
            if (wall.some(o=>{
              const [a,b]=aperture(o)
              return a<y+height*.5+.15&&b>y-height*.5-.15&&faceDistance(f,u,o.u)<o.w*.5+.74
            })) continue
            if ([-.55,0,.55].some(t=>blocked(faceAt(f,u+t).p,y-height*.5-.22,y+height*.5))) continue
            const o=open(h,f.side,u,.72,y,height,'window')
            wall.push(o)
            note('bays',o.p,y,h.id)
          }
        }
        if (h.type==='house'&&hasRoof(h)&&f.side%2&&h.pitch>=1.5) {
          const height=Math.min(1.05,h.pitch*.55),y=top+.18+height*.5
          if (!blocked(f.p,top,y+height*.5)) {
            const o=open(h,f.side,f.len*.5,.64,y,height,'window')
            o.attic=true
            wall.push(o)
            note('gable',f.p,y,h.id)
          }
        }
      }
      if (!masonry) {
        frames.push(frameFacade(h,f,wall))
        if (!f.side) note('frame',f.p,top-.1,h.id)
      }
      if (h.h>=4.2) {
        const y=top-1.17
        const slots=clearBays(f,wall,y-.86,y+.86,.27).sort(([a,b],[c,d])=>(d-c)-(b-a))
        for (const [a,b] of slots) {
          if (b-a<1.02) continue
          const frame=faceAt(f,(a+b)/2)
          if (!occupied.claim(footprint(offset(frame,0,.16),frame.dir,.91,.26,y-.84,y+.86),blocked)) continue
          banners.push({...frame,h,y})
          note('banner',frame.p,y,h.id)
          break
        }
      }
    }
  }

  for (const o of openings.filter(o=>o.kind==='door'&&o.y>o.h.y+.1)) {
    if (terraces.some(t=>t.h===o.h&&t.y===o.y&&t.edges.some(e=>distance(e.a.inner,o.p)<.42))) continue
    const deck=terrace(o,obstruction(o.h))
    if (deck) {
      for (const [i,edge] of deck.edges.entries()) {
        const p=edge.a.outer,low=ground(p)
        if (i%7||street(p,.27)||low>o.y-.8||obstruction(o.h)(p,low,o.y)) continue
        if (openings.some(d=>d.kind==='door'&&d.y<o.y&&distance(d.p,p)<d.w*.5+.69)) continue
        if (occupied.claim(footprint(p,[1,0],.2,.2,low,o.y))) edge.support=low
      }
      terraces.push(deck)
      note('balcony',offset(o.f,0,.74),o.y+.37,o.h.id)
    }
  }
  for (const h of d.supports) {
    if (d.corbels.some(o=>o.h===h)) continue
    note('supports',[h.x,h.z],h.y*.58,h.id)
    const posts=[]
    const sites=isRound(h)?Array.from({length:8},(_,i)=>[Math.cos(i*Math.PI/4)*.4,Math.sin(i*Math.PI/4)*.4]):
      [[-.4,-.4],[0,-.4],[.4,-.4],[.4,.4],[0,.4],[-.4,.4]]
    for (const [x,z] of sites) {
      const p=housePoint(h,[x*h.w,z*h.d])
      let low=ground(p)
      for (const other of houses) {
        if (other===h || !solidAt(other,p,low,h.y)) continue
        low=Math.max(low,roofHeight(other,p))
      }
      if (low>=h.y) continue
      posts.push({p,low})
      if (low>ground(p)+.05) note('rooftop',p,low+.12,h.id)
    }
    landings.push({h,posts})
  }
  const sockets=[]
  for (const o of openings) {
    const {h,f,y,p,w,height}=o
    if (o.kind==='door') {
      occupied.items.push(footprint(offset(f,0,.56),f.dir,w+.33,1.18,y,y+height))
      continue
    }
    if (o.kind!=='window') continue
    if (!h.storefront&&(h.masonry||h.type==='tower'&&(!h.timber||isRound(h)))) {
      o.pointed=true
      note('lancet',p,y,h.id)
    }
    if (!o.attic) sockets.push({host:h,p:offset(f,0,.2),out:f.out,y:y+.2,o})
  }

  for (const o of openings) {
    const {h,f,y,w,height}=o,blocked=obstruction(h)
    if (o.kind==='window'&&(!o.pointed||isRound(h)&&h.h<4.2)) {
      const room=w*.5+.44
      const bay=footprint(offset(f,0,.14),f.dir,room*2,.27,y-height*.5,y+height*.5)
      if ((f.closed||o.u>=room&&o.u+room<=f.len)&&!openings.some(q=>q!==o&&q.h===h&&q.side===o.side&&
          faceDistance(f,q.u,o.u)<room+q.w*.5+.08&&aperture(q)[0]<bay.high&&aperture(q)[1]>bay.low)&&occupied.claim(bay,blocked)) {
        o.shutters=true
        note('shutters',o.p,y,h.id)
      }
      const p=offset(f,0,.24)
      if (occupied.claim(footprint(p,f.dir,w,.33,y-height*.5-.31,y-height*.5-.01),blocked)) {
        decorations.push({type:'box',o,p,y:y-height*.5-.13})
        note('windowClutter',p,y-.55,h.id)
      }
    }
    if (o.kind==='door'&&h.storefront&&h.y+h.h-y>height+1.4) {
      const v=y+height+.76
      if (occupied.claim(footprint(offset(f,0,.19),f.dir,.86,.28,v-.68,v+.68),blocked)) {
        banners.push({...f,h,y:v})
        note('banner',o.p,v,h.id)
      }
    }
    if (o.kind==='door'&&Math.abs(y-ground(o.p))<.27) {
      let placed=false
      for (const width of [1.36,.72]) {
        for (const sign of [-1,1]) {
          const u=sign*(w*.5+width*.5+.18)
          const frame=faceAt(f,o.u+u),p=offset(frame,0,.56)
          if (!f.closed&&(o.u+u<width*.48||o.u+u>f.len-width*.48)) continue
          const box=footprint(p,frame.dir,width,.85,y,y+.88)
          if (!occupied.claim(box,(q,lo,hi)=>blocked(q,lo,hi)||street(q,.1)||Math.abs(ground(q)-y)>.12)) continue
          const market=width>1
          decorations.push({type:market?'market':'doorProps',p,y,o,frame})
          note('doorClutter',p,y+.4,h.id)
          if (market) note('market',p,y+.55,h.id)
          placed=true
          if (!h.storefront) break
        }
        if (placed) break
      }
      if (h.storefront&&f.closed) {
        for (const side of [-1,1]) {
          const frame=faceAt(f,o.u+side*(w*.5+2.62)),p=offset(frame,0,.56)
          if (!occupied.claim(footprint(p,frame.dir,1.36,.85,y,y+.88),(q,lo,hi)=>blocked(q,lo,hi)||street(q,.1))) continue
          decorations.push({type:'market',p,y,o,frame})
          note('market',p,y+.55,h.id)
        }
      }
    }
  }
  const links=connect(sockets,{minLength:.75,maxLength:6.7,maxRise:1,facing:.76,
    blocked:({p,y})=>houses.some(h=>solidAt(h,p,y-.48,y,.025))||
      barriers.some(b=>{
        if (b.type!=='wall') return false
        const {segment:i,t,d}=nearest(p,b.points)
        const s=b.stations[i]+t*(b.stations[i+1]-b.stations[i])
        return y-.48<ground(p)+wallCrest(b,s)&&d<widthAt(b,s)*.5
      })})
  for (const link of links) {
    const {p,y}=link.at(.5)
    link.flags=y>2.6
    note(link.flags?'bunting':'laundry',p,y,link.a.host.id)
  }
  return {frames,terraces,crowns,banners,landings,links,dormers,occupied}
}

export function fitDecoration(attach,type,d) {
  const {host,side}=attach,f=faces(host)[side]
  const q=nearest(attach.p,f.points)
  const u=f.stations[q.segment]+q.t*(f.stations[q.segment+1]-f.stations[q.segment])
  const light=type==='lantern'
  const wall=d.openings.filter(o=>o.h===host&&o.side===side)
  const low=host.y+(light?1.26:.13),high=host.y+(light?1.87:2.31)
  f.obstructions=facadeContacts(d,host,f)
  const options=clearBays(f,wall,low,high,light?.26:.37).map(([a,b])=>clamp(u,a,b))
  options.sort((a,b)=>Math.abs(a-u)-Math.abs(b-u))
  const site=options.find(t=>Math.abs(t-u)<1.15)
  if (site===undefined) return null
  return {...attach,...faceAt(f,site)}
}
