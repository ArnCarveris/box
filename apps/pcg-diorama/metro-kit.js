import {add,color,mix,mul,point3} from './geometry.js'
import {offset} from './layout.js'
import {metroLightCellSize,metroLightGridSize} from './metro-bounds.js'

export const [ink,tar,iron,alloy,dust,bone,red,gold,teal,blue,white,hot,cyan,pink,amber,grass,glass,clay]=
  ['111620','272733','424552','849297','ada395','e4d3af','bb3726','f5ad27','197479','155382','edffff','ff3220','29faff','ff3195','ff9b37','397c5d','153543','a75936'].map(color)
export const accents=[pink,amber,cyan,hot,cyan,gold,pink,cyan]
export const pi=Math.PI
export function kit(m,f) {
  const pos=(x,y,z)=>point3(offset(f,x,z),y)
  const box=(x,y,z,w,h,d,c=iron,mat=0,grade=0,cross=0)=>m.box(pos(x,y,z),[w,h,d],c,f.a,mat,grade,cross)
  const beam=(a,b,r,c=iron,n=5,r1=r)=>m.tube(pos(...a),pos(...b),r,r1,c,n)
  const panel=(x,y,z,w,h,c,mat=0,uv=[[0,0],[1,0],[1,1],[0,1]])=>m.quad(pos(x-w/2,y-h/2,z),pos(x+w/2,y-h/2,z),pos(x+w/2,y+h/2,z),pos(x-w/2,y+h/2,z),c,mat,m.clip,uv)
  const lamp=(x,y,z,c,power)=>m.emitters.push([...pos(x,y,z),power,...c,0])
  function sign(x,y,z,w,h,i,lit=1) {
    const u=i%4*.25+.002,v=Math.floor(i/4)*.5+.002
    panel(x,y,z,w,h,mul(white,lit),13,[[u,v+.496],[u+.246,v+.496],[u+.246,v],[u,v]])
  }
  function text(x,y,z,w,h,i,c=white) {
    const u=i%4*256,v=Math.floor(i/4)*80
    panel(x,y,z,w,h,c,14,[[u,v+79],[u+255,v+79],[u+255,v],[u,v]])
  }
  return {pos,box,beam,panel,lamp,sign,text}
}

export function ring(m,f,r,y,h,c,mat=0,n=36,i=0) {
  const {pos}=kit(m,f)
  const p=(j,t)=>pos(r*Math.sin(j*2*pi/n),y+t,r*Math.cos(j*2*pi/n))
  for(let j=0;j<n;j++){
    const v=mat===13?Math.floor(i/4)*.5+.002:0,d=mat===13?.496:1
    const x=mat===13?(i%4)*.25+(j%6)*.041+.002:j
    const w=mat===13?.041:1
    m.quad(p(j,0),p(j+1,0),p(j+1,h),p(j,h),c,mat,m.clip,[[x,v+d],[x+w,v+d],[x+w,v],[x,v]])
  }
}
export function rope(m,a,b,sag,r,c=ink,n=10) {
  const p=t=>add(mix(a,b,t),[0,-sag*4*t*(1-t),0])
  for(let i=0;i<n;i++)m.tube(p(i/n),p((i+1)/n),r,r,c,4)
}
export function gridLights(emitters,boxes) {
  const size=metroLightGridSize,step=metroLightCellSize,center=(size-1)/2
  const grid=new Float32Array(size*size*80)
  const cells=Array.from({length:size*size},()=>[])
  for(const l of emitters){
    const x=l[0]/step+center,z=l[2]/step+center
    for(let j=Math.max(0,Math.floor(z)-2);j<Math.min(size,z+3);j++)
      for(let i=Math.max(0,Math.floor(x)-2);i<Math.min(size,x+3);i++)
        cells[j*size+i].push(l)
  }
  for(let j=0;j<size;j++)for(let i=0;i<size;i++) {
    const x=(i-center)*step,z=(j-center)*step,start=(size*j+i)*80
    const score=l=>((l[0]-x)**2+(l[2]-z)**2+3)/l[3]
    const near=cells[size*j+i].sort((a,b)=>score(a)-score(b)).slice(0,8)
    near.forEach((l,k)=>grid.set(l,start+k*8))
    let count=0
    for(const b of boxes) {
      if(Math.abs(b.p[0]-x)>b.halfX+6||Math.abs(b.p[1]-z)>b.halfZ+6)continue
      grid.set([...b.p,b.halfX,b.halfZ],start+64+count*4)
      if(++count===4)break
    }
  }
  return grid
}
