export const streetNames=['DELTA','SHIN','VOLT','NORTH','ORBIT','BAY','ION','EAST','QUAY','MIRA','GATE','JUNO','ARC','PORT','RISE','LOOP']

export function signAtlas(device) {
  const canvas=new OffscreenCanvas(1024,1024)
  const ctx=canvas.getContext('2d')
  const words=['NOVA','軌道','ZERO','ÆON','HOTEL','KAI','未来','SORA','RUSH','夜市','24H','RAMEN','MOTEL','東京','DATA','VANTA',
    'PULSE','01','LUNA','雨','FLUX','NITE','光','CYAN','SOL','WAVE','88','夢','TEK','OMNI','CITY','NEON',...streetNames]
  ctx.fillStyle='black'
  ctx.fillRect(0,0,1024,1024)
  ctx.fillStyle='white'
  ctx.textAlign='center'
  ctx.textBaseline='middle'
  for (const [i,label] of words.entries()) {
    const x=(i%4)*256+128,y=Math.floor(i/4)*80+40
    ctx.font='900 62px Helvetica Neue, Arial, sans-serif'
    ctx.fillText(label,x,y+2,226)
    if (i>=32) ctx.strokeRect(x-124,y-36,248,72)
  }
  const texture=device.createTexture({size:[1024,1024],format:'rgba8unorm',usage:GPUTextureUsage.TEXTURE_BINDING|GPUTextureUsage.COPY_DST|GPUTextureUsage.RENDER_ATTACHMENT})
  device.queue.copyExternalImageToTexture({source:canvas},{texture},[1024,1024])
  return texture.createView()
}

export const bloomShader=`
@group(0) @binding(0) var scene: texture_2d<f32>;
@group(0) @binding(1) var linearSampler: sampler;
@group(0) @binding(2) var<uniform> camera: array<vec4f,9>;
fn speck(p: vec2f) -> f32 {
  return fract(sin(dot(p,vec2f(41.68,74.13)))*24841.63);
}
@vertex fn vs(@builtin(vertex_index) i:u32) -> @builtin(position) vec4f {
  return vec4f(f32((i<<1u)&2u)*2.-1.,f32(i&2u)*2.-1.,0.,1.);
}
@fragment fn fs(@builtin(position) pos:vec4f)->@location(0) vec4f {
  let px=1./vec2f(textureDimensions(scene));
  let uv=pos.xy*px;
  let base=textureSampleLevel(scene,linearSampler,uv,0.);
  if(camera[5].w>0.){return vec4f(base.rgb,1.);}
  let sky=mix(vec3f(.057,.13,.2),mix(vec3f(.12,.49,.72),vec3f(.87,.83,.74),smoothstep(0.,.75,uv.y)),camera[7].w);
  var glow=vec3f(0);
  for (var k=0;k<20;k++) {
    let theta=f32(k)*2.39996;
    let r=1.4+f32(k*k)*.042;
    let q=textureSampleLevel(scene,linearSampler,uv+px*r*vec2f(cos(theta),sin(theta)),0.).rgb;
    glow+=q*smoothstep(.58,.95,max(q.x,max(q.y,q.z)))*(.129-.0045*f32(k));
  }
  glow*=.37-.17*camera[7].w;
  glow+=vec3f((speck(pos.xy)-.5)*.021);
  let v=uv-vec2f(.5);
  return vec4f((base.rgb+sky*(1.-base.a)+glow)*(1.02-.29*dot(v,v)),1.);
}
`
