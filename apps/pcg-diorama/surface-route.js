import {distance,sub,norm,add,mul} from './geometry.js'

export function surfaceRoute(start,end,sample,spacing=.36) {
  const steps=[[1,0],[0,1],[-1,0],[0,-1],[1,1],[-1,1],[1,-1],[-1,-1]]
  const open=[],visited=new Map()
  const push=item=>{
    let i=open.length
    while (i>0) {
      const parent=(i-1)>>1
      if (open[parent].score<=item.score) break
      open[i]=open[parent]
      i=parent
    }
    open[i]=item
  }
  const pop=()=>{
    const first=open[0],last=open.pop()
    if (open.length) {
      let i=0
      while (i*2+1<open.length) {
        let child=i*2+1
        if (open[child+1]?.score<open[child].score) child++
        if (last.score<=open[child].score) break
        open[i]=open[child]
        i=child
      }
      open[i]=last
    }
    return first
  }
  const cell=(x,z)=>{
    const key=x+4096*z
    if (!visited.has(key)) {
      const p=[start[0]+x*spacing,start[1]+z*spacing]
      const y=sample(p)
      visited.set(key,y==null?null:{x,z,p,y,cost:Infinity})
    }
    return visited.get(key)
  }
  const root=cell(0,0)
  if (!root) return []
  root.cost=0
  push({node:root,score:0})
  while (open.length&&visited.size<9000) {
    const {node}=pop()
    if (node.done) continue
    node.done=true
    if (distance(node.p,end)<spacing*.82) {
      const points=[end]
      let dir=null
      for (let n=node;n;n=n.prev) {
        if (n.dir!==dir&&distance(points.at(-1),n.p)>.01) points.push(n.p)
        dir=n.dir
      }
      return points.reverse()
    }
    for (const [i,[dx,dz]] of steps.entries()) {
      const q=cell(node.x+dx,node.z+dz)
      if (!q||q.done) continue
      if (dx&&dz&&(!cell(node.x+dx,node.z)||!cell(node.x,node.z+dz))) continue
      const rise=Math.abs(q.y-node.y)
      if (rise>spacing*.94) continue
      const cost=node.cost+spacing*(dx&&dz?Math.SQRT2:1)+rise*.8+(node.prev&&node.dir!==i?.56:0)
      if (cost>=q.cost) continue
      q.cost=cost
      q.prev=node
      q.dir=i
      push({node:q,score:cost+distance(q.p,end)})
    }
  }
  return []
}

export function fillet(points,radius) {
  const result=[points[0]]
  for (let i=1;i<points.length-1;i++) {
    const p=points[i],a=points[i-1],b=points[i+1]
    const r=Math.min(radius,distance(a,p)*.43,distance(b,p)*.43)
    const u=mul(norm(sub(a,p)),r),v=mul(norm(sub(b,p)),r)
    for (const t of [0,.33,.67,1]) result.push(add(p,add(mul(u,(1-t)**2),mul(v,t*t))))
  }
  result.push(points.at(-1))
  return result
}
