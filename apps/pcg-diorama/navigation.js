import {add,clamp,mul,norm,sub} from './geometry.js'
import {axes,cameraEye,lens} from './render.js'

export function navigation(canvas,camera,prepare) {
  const buttons=[...document.querySelectorAll('[data-camera]')]
  const keys=new Set()
  let saved,returnToEditor,drag=false,last=0
  function refresh() {
    document.body.classList.toggle('walking',!!camera.eye)
    for (const b of buttons) b.setAttribute('aria-pressed',String(b.dataset.camera===(camera.eye?'fps':camera.perspective?'perspective':'ortho')))
  }
  function leave() {
    if (!saved) return
    Object.assign(camera,saved)
    delete camera.eye
    saved=null
    returnToEditor?.()
    returnToEditor=null
    drag=false
    keys.clear()
    if (document.pointerLockElement===canvas) document.exitPointerLock()
    refresh()
  }
  function mode(key) {
    const walking=!!camera.eye
    leave()
    if (key==='fps') {
      if (walking) return
      saved=structuredClone(camera)
      returnToEditor=prepare()
      const {forward}=axes(camera)
      const eye=cameraEye(camera)
      if(camera.perspective&&eye[1]<3&&eye[1]>.25) camera.eye=eye
      else {
        const reach=clamp(camera.scale*.7,4,14)
        camera.eye=sub(camera.target,mul(norm([forward[0],0,forward[2]]),reach))
        camera.eye[1]=Math.max(1.68,camera.target[1]+.55)
        camera.pitch=clamp(Math.atan2(camera.eye[1]-camera.target[1],reach)-.09,-.12,.18)
      }
      camera.perspective=true
      canvas.focus({preventScroll:true})
      last=performance.now()
    } else {
      camera.perspective=key==='perspective'
      if (!camera.perspective) camera.pitch=Math.max(.3,camera.pitch)
    }
    refresh()
  }
  for (const b of buttons) b.onclick=()=>mode(b.dataset.camera)
  window.addEventListener('keydown',e=>{
    if (e.ctrlKey||e.metaKey||e.altKey||e.target.matches('input,select,textarea')) return
    const k=e.code
    if (!camera.eye&&k!=='KeyG'&&k!=='KeyO') return
    e.stopImmediatePropagation()
    e.preventDefault()
    if (k==='KeyG'||k==='Escape') {
      if (!e.repeat) mode('fps')
    } else if (k==='KeyO') {
      if (!e.repeat) mode(camera.perspective?'ortho':'perspective')
    } else keys.add(k)
  },true)
  window.addEventListener('keyup',e=>keys.delete(e.code))
  window.addEventListener('blur',()=>{keys.clear();drag=false})
  canvas.addEventListener('pointerdown',e=>{
    if (!camera.eye) return
    e.stopImmediatePropagation()
    drag=true
    canvas.setPointerCapture(e.pointerId)
    if (!document.pointerLockElement) canvas.requestPointerLock?.()?.catch(()=>{})
  },true)
  window.addEventListener('pointerup',()=>{drag=false})
  window.addEventListener('mousemove',e=>{
    if (!camera.eye||(!drag&&document.pointerLockElement!==canvas)) return
    camera.yaw-=e.movementX*.0028
    camera.pitch=clamp(camera.pitch+e.movementY*.0028,-1.54,1.54)
  })
  document.addEventListener('pointerlockchange',()=>{
    if (!document.pointerLockElement&&camera.eye) leave()
  })
  function tick(now) {
    if (!camera.eye) return
    const held=k=>Number(keys.has(k))
    const dt=clamp((now-last)*.001,0,.06)
    last=now
    camera.yaw+=(held('ArrowLeft')-held('ArrowRight'))*dt*1.65
    camera.pitch=clamp(camera.pitch+(held('ArrowDown')-held('ArrowUp'))*dt*1.45,-1.54,1.54)
    const {forward,right}=axes({yaw:camera.yaw,pitch:0})
    const dir=add(mul(forward,held('KeyW')-held('KeyS')),mul(right,held('KeyD')-held('KeyA')))
    dir[1]=held('KeyE')-held('KeyQ')
    const speed=held('ShiftLeft')||held('ShiftRight')?11:3.45
    camera.eye=add(camera.eye,mul(norm(dir),dt*speed))
    camera.eye[1]=clamp(camera.eye[1],.22,145)
    camera.target=add(camera.eye,mul(axes(camera).forward,camera.scale/lens))
  }
  return {mode,tick,leave,refresh}
}
