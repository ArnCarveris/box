import {random} from './geometry.js'

export function ormAtlas(device){
  const size=128
  const surfaces=[
    [.95,.81,0],[.96,.63,0],[.94,.44,.88],[1,.19,0],[.98,.26,0],[.88,.76,0],[.97,.36,.16]
  ]
  const data=new Uint8ClampedArray(size*size*4*surfaces.length)
  surfaces.forEach(([ao,rough,metal],layer)=>{
    for(let y=0;y<size;y++)for(let x=0;x<size;x++){
      const grit=random(x,y+layer*size)-.5
      const grain=random(x>>2,y>>2)-.5
      const grooves=layer===2&&y%32===0||layer===1&&Math.min(x%64,y%32)<2
      const stain=.5*Math.sin(x*Math.PI/32)*Math.cos(y*Math.PI/16)
      const wear=grit*.14+grain*.09+stain*.08
      const i=4*((layer*size+y)*size+x)
      data[i]=255*(ao+wear*.46-(grooves?.22:0))
      data[i+1]=255*(rough+wear+(grooves?.18:0))
      data[i+2]=255*metal*(grooves?.45:1)
      data[i+3]=255
    }
  })
  const extent=[size,size*surfaces.length]
  const texture=device.createTexture({size:extent,format:'rgba8unorm',usage:GPUTextureUsage.TEXTURE_BINDING|GPUTextureUsage.COPY_DST})
  device.queue.writeTexture({texture},data,{bytesPerRow:size*4},extent)
  return texture.createView()
}

export const materialShader=`
@group(0) @binding(4) var<storage,read> lamps:array<vec4f>;
@group(1) @binding(2) var signs:texture_2d<f32>;
@group(1) @binding(3) var ormMap:texture_2d<f32>;
@group(1) @binding(4) var mirrorMap:texture_2d<f32>;
@group(1) @binding(5) var wetSampler:sampler;

fn ormAt(p:vec3f,n:vec3f,m:u32,city:bool)->vec3f{
  let town=array<u32,16>(0,5,1,1,3,0,0,5,1,4,0,0,0,0,0,0);
  let urban=array<u32,16>(0,5,1,2,1,5,4,2,6,4,4,4,4,4,4,0);
  let layer=select(town[m],urban[m],city);
  let plane=select(select(p.xy,p.zy,abs(n.x)>abs(n.z)),p.xz,abs(n.y)>.68);
  let uv=fract(plane*select(.87,.32,city));
  let coord=(uv*127.+vec2f(.5,.5+128.*f32(layer)))/vec2f(textureDimensions(ormMap));
  var orm=textureSampleLevel(ormMap,wetSampler,coord,0.).rgb;
  if(city && (m==1u||m==2u||m==8u) && n.y>.85){
    orm.g=mix(orm.g,.22,view.clock.w);
  }
  return orm;
}
fn ormColor(orm:vec3f)->vec4f{
  let mode=u32(view.lightUp.w);
  return vec4f(select(orm,vec3f(orm[clamp(mode,2u,4u)-2u]),mode>1u),1.);
}
fn reflectance(base:vec3f,orm:vec3f,n:vec3f,v:vec3f,l:vec3f)->vec3f{
  let nl=max(dot(n,l),0.);
  let nv=max(dot(n,v),.001);
  let h=normalize(v+l);
  let nh=max(dot(n,h),0.);
  let a2=pow(max(.16,orm.g),4.);
  let d=nh*nh*(a2-1.)+1.;
  let distribution=a2/(3.14159265*d*d);
  let k=(orm.g+1.)*(orm.g+1.)*.125;
  let visibility=.25/(mix(nv,1.,k)*mix(nl,1.,k));
  let f0=mix(vec3f(.04),base,orm.b);
  let fresnel=f0+(1.-f0)*pow(1.-clamp(dot(v,h),0.,1.),5.);
  return nl*((1.-fresnel)*(1.-orm.b)*base*.31831+fresnel*distribution*visibility);
}
fn illuminate(base:vec3f,orm:vec3f,n:vec3f,v:vec3f,sun:vec3f,sky:vec3f,key:vec3f)->vec3f{
  let f0=mix(vec3f(.04),base,orm.b);
  let indirect=sky*orm.r*(base*(1.-orm.b)+f0*(1.-.6*orm.g));
  return indirect+key*reflectance(base,orm,n,v,sun);
}
`
