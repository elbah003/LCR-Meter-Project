/* Local, dependency-free 3D inspection. Geometry is supplied by prepare_assets.py. */
function mountLCRViewer(root, data) {
  const canvas=root.querySelector('canvas'), ctx=canvas.getContext('2d');
  const select=root.querySelector('[data-view]'), slider=root.querySelector('[data-layer]');
  const note=root.querySelector('[data-note]'), layerLabel=root.querySelector('[data-layer-label]');
  const state={yaw:-0.4,pitch:0.95,zoom:1,view:root.dataset.initialView||'mesh',layer:data.gcode.layers.length-1};
  function decode(s){const bytes=Uint8Array.from(atob(s),c=>c.charCodeAt(0));return new Float32Array(bytes.buffer);}
  const parts=data.parts.map(p=>({...p,v:decode(p.positions)}));
  const paths=decode(data.gcode.positions);
  let width=800,height=470,drag=null;
  function project(x,y,z,center,scale){
    x-=center[0]; y-=center[1]; z-=center[2];
    const a=x*Math.cos(state.yaw)-y*Math.sin(state.yaw), b=x*Math.sin(state.yaw)+y*Math.cos(state.yaw);
    const c=b*Math.cos(state.pitch)-z*Math.sin(state.pitch), d=b*Math.sin(state.pitch)+z*Math.cos(state.pitch);
    return [width/2+a*scale,height/2-c*scale,d];
  }
  function render(){
    const css=getComputedStyle(root), color=css.getPropertyValue('--foreground').trim()||'#222';
    const accent=css.getPropertyValue('--viz-series-1').trim()||css.getPropertyValue('--blue').trim()||'#4089b4';
    const material=css.getPropertyValue('--primary').trim()||'#546b76';
    ctx.clearRect(0,0,width,height);
    const isPath=state.view==='toolpath';
    const selected=state.view==='part0'?[parts[0]]:state.view==='part1'?[parts[1]]:parts;
    const box=isPath?data.gcode.bounds:state.view.startsWith('part')?selected[0].bounds:data.bounds;
    const center=box.map(b=>(b[0]+b[1])/2), extent=Math.hypot(...box.map(b=>b[1]-b[0]));
    const scale=Math.min(width,height)*0.83/extent*state.zoom;
    if(isPath){
      const end=data.gcode.layers[state.layer].end, start=state.layer?data.gcode.layers[state.layer-1].end:0;
      for(const pass of [0,1]){
        ctx.beginPath();ctx.strokeStyle=pass?accent:color;ctx.globalAlpha=pass?1:0.14;ctx.lineWidth=pass?1.3:0.65;
        for(let i=pass?start:0;i<(pass?end:start);i++){
          const k=i*6,a=project(paths[k],paths[k+1],paths[k+2],center,scale),b=project(paths[k+3],paths[k+4],paths[k+5],center,scale);
          ctx.moveTo(a[0],a[1]);ctx.lineTo(b[0],b[1]);
        }ctx.stroke();
      }ctx.globalAlpha=1;
      note.textContent=`Extrusion paths through layer ${state.layer+1} of ${data.gcode.layers.length} · Z ${data.gcode.layers[state.layer].z.toFixed(2)} mm · travel moves omitted`;
    }else{
      const faces=[];
      selected.forEach((part,pi)=>{
        for(let i=0;i<part.v.length;i+=9){
          const points=[0,3,6].map(j=>project(part.v[i+j],part.v[i+j+1],part.v[i+j+2],center,scale));
          const a=points[0],b=points[1],c=points[2];
          const u=[b[0]-a[0],b[1]-a[1],(b[2]-a[2])*scale],v=[c[0]-a[0],c[1]-a[1],(c[2]-a[2])*scale];
          const normal=[u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]];
          const length=Math.hypot(...normal)||1;
          const light=Math.abs((normal[0]*-.35+normal[1]*-.5+normal[2]*.8)/length);
          faces.push({points,depth:(a[2]+b[2]+c[2])/3,light,pi});
        }
      });
      faces.sort((a,b)=>a.depth-b.depth);
      faces.forEach(f=>{
        ctx.beginPath();f.points.forEach((p,i)=>i?ctx.lineTo(p[0],p[1]):ctx.moveTo(p[0],p[1]));ctx.closePath();
        ctx.fillStyle=f.pi===1?accent:material;ctx.fill();
        ctx.fillStyle=`rgba(255,255,255,${0.09+f.light*.43})`;ctx.fill();
        ctx.strokeStyle=color;ctx.globalAlpha=.05;ctx.lineWidth=.35;ctx.stroke();ctx.globalAlpha=1;
      });
      note.textContent=selected.length===1?`${selected[0].name} · ${selected[0].size.join(' × ')} mm`:'Lid + retainer in supplied print layout · separate parts, not an assembled case';
    }
    root.querySelector('[data-layer-wrap]').hidden=!isPath;
    layerLabel.textContent=`Layer ${state.layer+1} / ${data.gcode.layers.length}`;
  }
  function size(){width=root.clientWidth;height=root.dataset.presentation==='hero'?Math.max(160,root.clientHeight-root.querySelector('.viz-controls').offsetHeight-note.offsetHeight-root.querySelector('[data-layer-wrap]').offsetHeight-40):Math.min(520,Math.max(300,width*.62));const dpr=Math.min(devicePixelRatio||1,2);canvas.width=width*dpr;canvas.height=height*dpr;canvas.style.width='100%';canvas.style.height=height+'px';ctx.setTransform(dpr,0,0,dpr,0,0);render();}
  function persist(){if(window.openai?.setWidgetState)window.openai.setWidgetState({modelContent:{view:state.view,layer:state.layer+1},privateContent:{...state}}).catch(()=>{});}
  select.addEventListener('change',()=>{state.view=select.value;state.zoom=1;render();size();persist();});
  slider.max=data.gcode.layers.length-1;slider.value=state.layer;
  slider.addEventListener('input',()=>{state.layer=+slider.value;render();});slider.addEventListener('change',persist);
  canvas.addEventListener('pointerdown',e=>{drag={x:e.clientX,y:e.clientY};canvas.setPointerCapture(e.pointerId);});
  canvas.addEventListener('pointermove',e=>{if(!drag)return;state.yaw+=(e.clientX-drag.x)*.009;state.pitch=Math.max(-Math.PI,Math.min(Math.PI,state.pitch+(e.clientY-drag.y)*.009));drag={x:e.clientX,y:e.clientY};render();});
  canvas.addEventListener('pointerup',()=>{drag=null;persist();});canvas.addEventListener('pointercancel',()=>{drag=null;});
  canvas.addEventListener('wheel',e=>{e.preventDefault();state.zoom=Math.max(.25,Math.min(5,state.zoom*Math.exp(-e.deltaY*.001)));render();},{passive:false});
  root.querySelectorAll('[data-camera]').forEach(button=>button.addEventListener('click',()=>{
    const mode=button.dataset.camera;
    if(mode==='top'){state.yaw=0;state.pitch=0;state.zoom=1;}
    if(mode==='bottom'){state.yaw=0;state.pitch=Math.PI;state.zoom=1;}
    if(mode==='iso'){state.yaw=-.4;state.pitch=.95;state.zoom=1;}
    if(mode==='in')state.zoom=Math.min(5,state.zoom*1.2);
    if(mode==='out')state.zoom=Math.max(.25,state.zoom/1.2);
    render();persist();
  }));
  function restore(saved){if(!saved)return;const p=saved.privateContent;if(p&&['mesh','part0','part1','toolpath'].includes(p.view)){Object.assign(state,p);state.layer=Math.max(0,Math.min(data.gcode.layers.length-1,state.layer));select.value=state.view;slider.value=state.layer;}render();}
  select.value=state.view;
  restore(window.openai?.widgetState);window.addEventListener('openai:set_globals',e=>restore(e.detail?.globals?.widgetState));
  new ResizeObserver(size).observe(root);new MutationObserver(render).observe(document.documentElement,{attributes:true,attributeFilter:['class','style','data-theme']});
  size();
}
