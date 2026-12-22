import {metroBuildHalfSize,metroLandSize,metroLightCellSize,metroLightGridSize} from './metro-bounds.js'

export async function adAtlas(device) {
  const blob=await (await fetch(new URL('./metro-ads.png',import.meta.url))).blob()
  const image=await createImageBitmap(blob)
  const size=[image.width,image.height]
  const texture=device.createTexture({size,mipLevelCount:7,format:'rgba8unorm',usage:GPUTextureUsage.TEXTURE_BINDING|GPUTextureUsage.COPY_DST|GPUTextureUsage.RENDER_ATTACHMENT})
  device.queue.copyExternalImageToTexture({source:image},{texture},size)
  for(let level=1;level<7;level++){
    const [w,h]=size.map(v=>v>>level)
    const reduced=new OffscreenCanvas(w,h)
    const ctx=reduced.getContext('2d')
    ctx.imageSmoothingQuality='high'
    ctx.drawImage(image,0,0,w,h)
    device.queue.copyExternalImageToTexture({source:reduced},{texture,mipLevel:level},[w,h])
  }
  image.close()
  return texture.createView()
}
export const metroShader=`
@group(1) @binding(6) var advertisements:texture_2d<f32>;
@group(1) @binding(7) var landMap:texture_2d<f32>;
fn metroSurface(f:Fragment,n:vec3f,s:f32)->vec4f {
  let dx=dpdx(f.uv);
  let dy=dpdy(f.uv);
  let p=f.p;
  let m=f.material&15u;
  let day=view.lightTarget.w;
  let edit=view.lightRight.w;
  let eye=select(view.sceneCenter.xyz-normalize(view.forward.xyz)*65.,view.sceneCenter.xyz,view.sceneCenter.w>0.);
  let dist=length(eye-p);
  let v=normalize(eye*select(vec3f(1),vec3f(1,-1,1),mirror)-p);
  let sun=normalize(-view.lightForward.xyz);
  let fres=pow(1.-clamp(dot(n,v),0.,1.),3.);
  let planar=select(vec2f(p.x+p.z,p.y),p.xz,abs(n.y)>.7);
  let grain=hash(floor(planar*144.));
  let dirt=noise(planar*1.71)*.36+noise(planar*12.4)*.35+grain*.29;
  let stain=noise(planar*vec2f(4.,.43));
  var base=f.color*(.73+dirt*.46);
  var neon=vec3f(0);
  var orm=ormAt(p,n,m,true);
  var absorb=0.;
  if(view.lightUp.w>0.){return ormColor(orm);}

  let wet=m==1u||m==2u||m==8u;
  if(m==1u) {
    let tracks=abs(fract(f.uv.y*.24)-.5);
    base=vec3f(.165,.186,.22)*(.48+dirt)*(.72+smoothstep(.09,.27,tracks)*.35);
  }
  if(m==2u||m==4u) {
    let tile=planar*select(vec2f(.47,1.14),vec2f(1.27),m==2u);
    let t=abs(fract(tile)-.5);
    let edge= smoothstep(.48,.498,max(t.x,t.y));
    base*=(.92+.14*hash(floor(tile))-.51*edge)*(.73+.43*stain);
    if(m==2u&&p.y<.03){
      let variation=noise(p.xz*.33);
      let drift=vec2f(variation,noise(p.zx*.54))-.5;
      let ground=textureSampleLevel(landMap,wetSampler,clamp((p.xz+drift*1.74)/${metroLandSize}.+.5,vec2f(.002),vec2f(.998)),0.);
      let coverage=clamp(dot(ground.rgb,vec3f(1.32)),0.,1.);
      let growth=smoothstep(.13,.79,ground.r+(variation-.5)*.31+(dirt-.5)*.36);
      absorb=clamp(1.3*growth+.88*ground.g,0.,1.);
      orm.g=mix(orm.g,.94,absorb);
      let loam=mix(vec3f(.18,.23,.15),vec3f(.33,.44,.19),variation)*(.42+dirt*1.1+grain*.22);
      let stones=hash(floor(p.xz*15.+drift));
      let ballast=mix(vec3f(.24,.22,.21),vec3f(.48,.39,.28),variation)*(.48+dirt*.71+stones*.38);
      let joints=abs(fract(p.xz*vec2f(.53,1.06))-.5);
      let slabs=vec3f(.45,.451,.434)*(.63+stain*.17+dirt*.44-.37*smoothstep(.477,.5,max(joints.x,joints.y)));
      let paving=mix(base*.74,slabs,ground.b);
      base=mix(mix(paving,loam,growth),ballast,ground.g)* (1.-ground.a*.65);
      let grid=abs(fract(p.xz*.1)-.5);
      let boundary=max(abs(p.x),abs(p.z))-${metroBuildHalfSize}.;
      base+=edit*vec3f(.091,.19,.21)*((1.-coverage)*smoothstep(.489,.499,max(grid.x,grid.y))*(1.-step(0.,boundary))+1.-smoothstep(.15,.85,abs(boundary)));
    }
  }
  if((f.material&64u)!=0u){
    let tint=hash(floor(f.uv*vec2f(8.,9.)));
    base*=.79+.45*tint+.21*f.uv.y;
    neon=base*(.13+.13*day);
  }
  if(m==5u){
    let patchiness=noise(p.xz*.5)+.44*noise(p.xz*6.);
    base*=.62+.33*patchiness+.32*grain;
    base+=vec3f(.11,.08,.024)*smoothstep(.85,1.2,patchiness);
  }
  if(m==8u) {base*=.49+.55*smoothstep(.31,.62,dirt);}
  if(m==6u||m==10u||m==12u) {
    let uv=vec2f(p.x+p.z,p.y-.1)*select(vec2f(.69,1./3.5),vec2f(1.4,.74),m==12u);
    let tile=abs(fract(uv)-.5);
    let bar=max(smoothstep(.462,.49,tile.x),smoothstep(.463,.49,tile.y));
    let id=hash(floor(uv));
    let inside=step(select(.63,.78,m==10u),id);
    let blind=step(.46,fract(p.y*5.3))*step(.59,id)*.3;
    let glass=mix(vec3f(.07,.17,.21),vec3f(.16,.47,.58),.13+.8*fres);
    base=mix(glass*(.59+id*.48),vec3f(.083,.104,.131),bar);
    neon+=(1.-bar)*(.36+.45*(1.-day))*inside*mix(vec3f(1.,.68,.34),vec3f(.47,.93,1.),step(.82,id))*(1.-blind)*(.58+.4*tile.y);
    neon+=vec3f(.14,.33,.43)*(.21+.8*fres)*(.36+.75*day)*(1.-bar)*(.67+stain*.54);
  }
  if(m==7u) {
    let r=length(f.uv-.5);
    base=mix(vec3f(.085+.21*step(.65,fract(r*13.))),base,step(.47,r));
  }
  if(m==11u||m==9u||m==14u||m==13u) {
    neon=f.color;
    if(m==9u){neon*=1.-smoothstep(.39,.5,length(f.uv-.5));}
    if(m==13u){neon*=textureSampleGrad(advertisements,wetSampler,f.uv,dx,dy).rgb*(.95+.052*cos(p.y*131.));}
    if(m==14u){neon*=textureSampleLevel(signs,wetSampler,f.uv/1024.,0.).r;}
    base=vec3f(.022);
  }
  let tile=vec2u(clamp(floor(p.xz/${metroLightCellSize}.+${metroLightGridSize/2}.),vec2f(0),vec2f(${metroLightGridSize-1})));
  let start=(tile.x+${metroLightGridSize}u*tile.y)*20u;
  var lampsAt=vec3f(0);
  var ao=1.;
  if(p.y<25.&&!mirror){
    for(var i=0u;i<16u;i+=2u){
      let l=lamps[start+i];
      if(l.w==0.){break;}
      let diff=l.xyz-p;
      let a=normalize(diff);
      let light=lamps[start+i+1u].rgb*l.w/(2.+dot(diff,diff));
      lampsAt+=light*(.06*base*base+reflectance(base*base,orm,n,v,a));
    }
    for(var j=16u;j<20u;j++){
      let box=lamps[start+j];
      if(box.z==0.){break;}
      let r=length(max(abs(p.xz-box.xy)-box.zw,vec2f(0)));
      ao*=1.-.58*exp(-r*.72-p.y*.65);
    }
  }
  let sky=mix(vec3f(.041,.076,.15),vec3f(.28,.36,.46),day)*(.79+.22*n.y)*ao;
  let direct=vec3f(4.7,3.11,1.84)*s*day;
  var c=sqrt(illuminate(base*base,orm,n,v,sun,sky,direct)+lampsAt*(1.18-.76*day));
  c+=neon;
  if(wet&&view.clock.w>0.&&!mirror&&p.y<.4&&n.y>.9) {
    let uv=f.position.xy*vec2f(view.right.w,view.up.w);
    let jitter=vec2f(noise(p.xz*6.3)-.5,dirt-.5)*vec2f(.014,.11);
    var refl=vec3f(0);
    for(var i=-1;i<=1;i++){
      refl+=textureSampleLevel(mirrorMap,wetSampler,uv+jitter+vec2f(0.,.006*f32(i)),0.).rgb/3.;
    }
    c+=refl*(1.-absorb)*view.clock.w*(.13+fres*.49)*smoothstep(.02,.84,noise(p.xz*.79));
  }
  if(m==1u){
    let lane=abs(f.uv.y);
    let band=fract((f.uv.x+noise(p.xz*.33)*.27)*.13);
    let repair=smoothstep(.494,.5,abs(band-.5));
    c*=1.-.27*repair;
    let grime=vec2f(noise(p.xz*.52),noise(p.xz*3.6));
    c+=vec3f(.107,.068,.04)*smoothstep(1.12,1.63,grime.x+grime.y)*smoothstep(3.,7.,lane);
  }
  let mist=mix(vec3f(.095,.19,.27),vec3f(.54,.67,.72),day);
  let depth=max(0.,dist-10.-edit*92.);
  c=mix(c,mist,(1.-exp(-depth*.0072))*(1.-.74*edit));
  if(m==15u||(f.material&16u)!=0u){c=mix(c,vec3f(.08,.87,.8),.49);}
  return vec4f(c,1.);
}
`
