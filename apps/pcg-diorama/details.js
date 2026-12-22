import {add, clamp, distance, mix, mul, norm, point3, random, sub} from './geometry.js'
import {divide, offset} from './layout.js'
import {faceAt, galleryHeight, isRound, roofHeight} from './surfaces.js'

export function glass(m,c,at,width,bottom,height,pointed=false) {
  const n=pointed?20:Math.ceil(width/.19)
  const rise=pointed?Math.min(height*.42,width*.67):0
  const spring=bottom+height-rise
  const peak=t=>spring+rise*Math.sqrt(Math.max(0,1-(t*t+Math.abs(t))*.5))
  const pane=(u,y)=>at(u,y,.008)
  const glass=pointed?mul(c.glass,.87):c.glass
  for (let i=0;i<n;i++) {
    const a=i*2/n-1,b=(i+1)*2/n-1
    const u=a*width*.5,v=b*width*.5,ya=peak(a),yb=peak(b)
    m.quad(pane(u,bottom),pane(v,bottom),pane(v,yb),pane(u,ya),glass,9,m.clip,
      [[u,0],[v,0],[v,yb-bottom],[u,ya-bottom]])
    if (pointed) {
      m.tube(at(u,ya,.04),at(v,yb,.04),.068,.068,i%5?c.pale:c.cutOak,6)
      if (Math.abs(a)<.51&&Math.abs(b)<.51) {
        for (const s of [-1,1]) {
          const arch=t=>at((t*.86+s*.5)*width*.5,spring+.012+rise*.44*Math.sqrt(Math.max(0,1-t*t*4)),.055)
          m.tube(arch(a),arch(b),.019,.019,c.pale,4)
        }
      }
    }
  }
  const count=Math.max(2,Math.round(width/.44))
  for (let i=1;i<count;i++) {
    const t=i*2/count-1,u=t*width*.5
    m.tube(at(u,bottom,.036),at(u,peak(t),.036),.026,.026,pointed?c.pale:c.oak,5)
  }
  if (pointed) {
    for (const s of [-1,1]) {
      const u=s*width*.5
      m.tube(at(u,bottom,.036),at(u,spring,.036),.069,.069,c.pale,6)
    }
    m.tube(at(-width*.62,bottom,.063),at(width*.62,bottom,.063),.077,.077,c.cutOak,5)
  }
}

function dormerMesh(m,c,o,wood,roof) {
  const {y,width,height,depth,h}=o,r=width*.5,top=y+height
  const at=(u,v,d)=>point3(offset(o,u,d),v)
  const angle=Math.atan2(o.dir[1],o.dir[0])
  const box=(x,v,w,t,col)=>m.box(at(x,v,0),[w,t,.12],col,angle)
  m.kit.dormer(m,c,at,width-.085,y+.055,height-.1)
  const back=roofHeight(h,offset(o,0,-depth))+.04
  const cap=(u,z)=>at(u,top+.04+(top+.04-back)*z/depth,z)
  const left=-r-.08,right=r+.08
  const a=cap(left,.14),b=cap(right,.14),q=cap(right,-depth),p=cap(left,-depth)
  m.quad(a,b,q,p,roof,3,m.clip,[[left,0],[right,0],[right,depth],[left,depth]])
  m.tube(a,b,.045,.045,wood,5)
  m.quad(at(-r,y-.27,-depth),at(r,y-.27,-depth),at(r,back,-depth),at(-r,back,-depth),wood)
  for (const s of [-1,1]) {
    const u=s*r
    box(u,(top+y)*.5,.093,height+.06,wood)
    m.quad(at(u,y-.27,-depth),at(u,y-.27,0),cap(u,0),cap(u,-depth),c.pale)
    m.tube(cap(s*right,-depth),cap(s*right,.14),.036,.036,wood,5)
  }
  box(0,y-.068,width+.09,.25,wood)
  box(0,top-.025,width+.07,.09,wood)
  m.box(at(0,y,.069),[width+.13,.08,.22],c.cutOak,angle)
}

function railing(m,c,a,b,y) {
  const len=distance(a,b)
  const beam=(h,r,col)=>m.tube(point3(a,y+h),point3(b,y+h),r,r,col,5)
  beam(.64,.05,c.lightOak)
  beam(.14,.043,c.oak)
  for (const t of divide(0,1,.19/len).slice(0,-1)) {
    const p=mix(a,b,t)
    m.tube(point3(p,y+.1),point3(p,y+.65),.033,.033,c.oak,4)
  }
}

function balcony(m,c,t,wood) {
  const {edges,y,closed}=t
  for (const [i,{a,b}] of edges.entries()) {
    const x=a.inner,z=b.inner,p=a.outer,q=b.outer
    const col=mul(c.lightOak,.93+random(i)*.14)
    m.quad(point3(x,y),point3(p,y),point3(q,y),point3(z,y),col)
    m.quad(point3(x,y-.13),point3(p,y-.13),point3(q,y-.13),point3(z,y-.13),wood)
    m.quad(point3(p,y-.13),point3(p,y),point3(q,y),point3(q,y-.13),wood)
    m.tube(point3(p,y-.025),point3(q,y-.025),.055,.055,c.cutOak,5)
    railing(m,c,p,q,y)
    if (edges[i].support!=null) {
      const bottom=edges[i].support
      m.tube(point3(p,bottom),point3(p,y),.129,.106,wood,4)
      m.box(point3(p,bottom+.11),[.28,.22,.28],c.stone)
      const along=norm(sub(q,p))
      for (const side of [-1,1]) m.tube(point3(p,y-.65),point3(add(p,mul(along,side*.45)),y-.11),.065,.065,wood,4)
    }
    if (i%4===0||i===edges.length-1) {
      m.tube(point3(p,y-.15),point3(p,y+.71),.072,.072,wood,4)
      m.tube(point3(x,y-.8),point3(p,y-.09),.089,.089,wood,4)
      m.tube(point3(x,y-.16),point3(p,y-.16),.092,.092,wood,4)
    }
  }
  if (!closed) {
    for (const a of [edges[0].a,edges.at(-1).b]) {
      railing(m,c,a.inner,a.outer,y)
      m.tube(point3(a.inner,y-.08),point3(a.outer,y-.08),.088,.088,wood,4)
    }
  }
}

function crown(m,c,{h,ring,openAir,entries},wood) {
  const y=h.y+h.h,top=y+galleryHeight(h)-.14,n=ring.length
  const stride=isRound(h)?4:n/4
  for (const [i,a] of ring.entries()) {
    const b=ring[(i+1)%n],dir=norm(sub(b.outer,a.outer))
    const angle=Math.atan2(dir[1],dir[0]),width=distance(a.outer,b.outer)
    const mid=mix(a.outer,b.outer,.5)
    const stone=mul(c.pale,.91+random(i,h.id)*.13)
    const at=(v,w,d,col)=>m.box(point3(mix(mid,mix(a.inner,b.inner,.5),.54),v),[w,d,.33],col,angle,6)
    at(y-.086,width+.01,.28,stone)
    at(y-.26,width+.012,.081,c.cutOak)
    if (i%2===0&&!entries.some(e=>distance(e.p,mid)<e.width*.6)) {
      at(y+.176,width*.98,.26,stone)
      at(y-.36,width*.51,.21,c.pale)
    }
    if (!openAir) continue
    m.tri([h.x,y,h.z],point3(a.inner,y),point3(b.inner,y),c.stone,5)
    m.tri([h.x,top,h.z],point3(a.inner,top),point3(b.inner,top),wood)
    m.tube(point3(a.inner,top-.06),point3(b.inner,top-.06),.099,.099,wood,5)
    if (i%stride!==0||entries.some(e=>distance(e.p,a.inner)<e.width*.5)) continue
    const p=a.inner
    m.tube(point3(p,y),point3(p,top),.116,.099,c.pale,8)
    for (const v of [y+.13,top-.14]) m.tube(point3(p,v-.09),point3(p,v+.09),.153,.164,c.cutOak,8)
    for (const j of [-1,1]) {
      const q=ring[(i+j*stride+n)%n].inner
      m.tube(point3(p,top-.49),point3(mix(p,q,.3),top-.06),.063,.063,wood,5)
    }
  }
}

export function pennant(m,c,o) {
  const at=(u,y,z=.19)=>point3(offset(o,u,z),o.y+y)
  const cloth=[c.rose,c.glass,c.ochre][o.h.id%3]
  m.tube(at(-.44,.8),at(.44,.8),.039,.039,c.lightOak,7)
  for (const s of [-1,1]) {
    m.tube(at(.31*s,.8,0),at(.31*s,.8),.032,.032,c.iron,5)
    m.gem(at(s*.44,.8),[.061,.08,.061],c.ochre,6)
    const a=at(s*.31,.78),b=at(s*.31,-.48)
    m.quad(a,b,at(0,-.8,.25),at(0,.78,.25),cloth)
    m.tube(a,b,.016,.016,c.flower,4)
    m.tube(b,at(0,-.8,.25),.016,.016,c.flower,4)
    m.tri(at(0,.45,.27),at(s*.18,.1,.23),at(0,-.21,.27),c.flower)
  }
}

export function details(m,c,d,h,wood,roof,preview) {
  for (const {f,beams} of d.frames.filter(o=>o.h===h)) {
    const at=(u,v)=>point3(offset(faceAt(f,u),0,.012),Math.min(h.y+h.h-.17,v))
    for (const [a,y,b,z,r] of beams) m.tube(at(a,y),at(b,z),r,r,wood,4)
  }
  for (const o of d.banners) if (o.h===h) m.kit.banner(m,c,o)
  for (const o of d.crowns) if (o.h===h) crown(m,c,o,wood)
  for (const o of d.terraces) if (o.h===h) {
    m.ghost=h.id===preview||o.sources.includes(preview)
    balcony(m,c,o,wood)
  }
  for (const o of d.dormers) if (o.h===h) {
    m.ghost=h.id===preview||o.id===preview
    dormerMesh(m,c,o,wood,roof)
  }
  m.ghost=h.id===preview
}

export function market(m,c,o) {
  const f={...o.frame,p:o.p},angle=Math.atan2(f.dir[1],f.dir[0])
  const at=(x,y,z)=>point3(offset(f,x,z),o.y+y)
  if (o.o.h.storefront) {
    for (const s of [-1,1]) {
      const p=at(s*.43,.185,.55)
      m.gem(p,[.23,.24,.23],c.ochre,10)
      m.tube(add(p,[0,.17,0]),add(p,[.034,.29,0]),.023,.016,c.darkLeaf,5)
    }
  }
  for (const sign of [-1,1]) {
    const x=sign*.312,y=sign<0?.12:0
    m.box(at(x,y+.12,0),[.57,.24,.63],c.lightOak,angle)
    for (const side of [-1,1]) {
      m.box(at(x,y+.28,side*.298),[.58,.14,.043],c.cutOak,angle)
      m.box(at(x+side*.271,y+.28,0),[.044,.16,.55],c.cutOak,angle)
      m.box(at(x+side*.247,y+.17,.309),[.055,.35,.04],c.lightOak,angle)
    }
    if (y) m.box(at(x,.06,0),[.52,.12,.54],c.oak,angle)
    for (let i=0;i<3;i++) for (let j=0;j<3;j++) {
      const p=at(x+(i-1)*.152,y+.346+random(i,j)*.05,(j-1)*.175)
      m.gem(p,[.096,.119,.094],sign<0?c.ochre:[c.lime,c.rose][j%2],8)
      m.tube(add(p,[0,.07,0]),add(p,[.018,.15,0]),.014,.01,c.darkLeaf,4)
    }
  }
}

export function suspension(m,c,link) {
  const at=t=>{
    const {p,y}=link.at(t)
    return point3(p,y)
  }
  const points=divide(0,1,.18/link.length)
  for (let i=1;i<points.length;i++) m.tube(at(points[i-1]),at(points[i]),.019,.019,c.linen,5)
  const n=clamp(Math.floor(link.length/(link.flags?.43:.62)),2,16)
  for (let i=0;i<n;i++) {
    const t=(i+.5)/n,r=.37/n
    const p=at(t-r),q=at(t+r),col=[c.rose,c.flower,c.glass,c.linen][i%4]
    if (link.flags) m.tri(p,q,add(at(t),[.04,-.37,.055]),col)
    else {
      const fall=[.06,-.38-(i%2)*.17,.1]
      m.quad(p,q,add(q,fall),add(p,fall),col)
    }
  }
}
