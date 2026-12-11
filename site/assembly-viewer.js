/* Actual enclosure meshes with a textured LCD surface. No external libraries. */
function mountAssemblyViewer(root, data) {
  const canvas=root.querySelector('canvas'), status=root.querySelector('[data-status]');
  const gl=canvas.getContext('webgl',{antialias:true,alpha:true});
  if(!gl){status.textContent='Enable graphics acceleration in Chrome to view the 3D model.';return;}
  const vertex=`attribute vec3 aPosition;attribute vec3 aNormal;attribute vec2 aUV;
    uniform mat3 uRotation;uniform vec3 uCenter;uniform vec3 uScale;
    varying vec3 vNormal;varying vec2 vUV;
    void main(){vec3 p=uRotation*(aPosition-uCenter);gl_Position=vec4(p.x*uScale.x,p.y*uScale.y,-p.z*uScale.z,1.0);vNormal=uRotation*aNormal;vUV=aUV;}`;
  const fragment=`precision mediump float;varying vec3 vNormal;varying vec2 vUV;
    uniform vec3 uColor;uniform bool uTextured;uniform sampler2D uTexture;
    void main(){if(uTextured){if(!gl_FrontFacing)discard;vec4 pixel=texture2D(uTexture,vUV);if(pixel.a<0.5)discard;gl_FragColor=pixel;}
    else{float light=abs(dot(normalize(vNormal),normalize(vec3(-0.35,-0.5,0.8))));gl_FragColor=vec4(uColor*(0.55+0.65*light),1.0);}}`;
  function shader(type,source){const s=gl.createShader(type);gl.shaderSource(s,source);gl.compileShader(s);if(!gl.getShaderParameter(s,gl.COMPILE_STATUS))throw new Error(gl.getShaderInfoLog(s));return s;}
  const program=gl.createProgram();gl.attachShader(program,shader(gl.VERTEX_SHADER,vertex));gl.attachShader(program,shader(gl.FRAGMENT_SHADER,fragment));gl.linkProgram(program);
  if(!gl.getProgramParameter(program,gl.LINK_STATUS))throw new Error(gl.getProgramInfoLog(program));
  gl.useProgram(program);gl.enable(gl.DEPTH_TEST);gl.depthFunc(gl.LEQUAL);
  const attrs=Object.fromEntries(['aPosition','aNormal','aUV'].map(n=>[n,gl.getAttribLocation(program,n)]));
  const uniforms=Object.fromEntries(['uRotation','uCenter','uScale','uColor','uTextured','uTexture'].map(n=>[n,gl.getUniformLocation(program,n)]));
  function buffer(values){const b=gl.createBuffer();gl.bindBuffer(gl.ARRAY_BUFFER,b);gl.bufferData(gl.ARRAY_BUFFER,new Float32Array(values),gl.STATIC_DRAW);return b;}
  function mesh(values,color,uv){
    const normals=new Float32Array(values.length);
    for(let i=0;i<values.length;i+=9){const ax=values[i+3]-values[i],ay=values[i+4]-values[i+1],az=values[i+5]-values[i+2],bx=values[i+6]-values[i],by=values[i+7]-values[i+1],bz=values[i+8]-values[i+2];
      const n=[ay*bz-az*by,az*bx-ax*bz,ax*by-ay*bx],length=Math.hypot(...n)||1;
      for(let j=0;j<9;j++)normals[i+j]=n[j%3]/length;}
    return {positions:buffer(values),normals:buffer(normals),uv:buffer(uv||new Float32Array(values.length/3*2)),count:values.length/3,color,textured:!!uv};
  }
  const meshes=data.parts.map(p=>{const bytes=Uint8Array.from(atob(p.positions),c=>c.charCodeAt(0));return mesh(new Float32Array(bytes.buffer),p.color);});
  // The LCD sits below the lid's round opening. Depth testing handles occlusion.
  if(data.lcd){
    const [x,y,z]=data.lcd.center,r=data.lcd.radius;
    const backing=[];
    for(let i=0;i<96;i++){
      const a=i*Math.PI/48,b=(i+1)*Math.PI/48,p=[x+r*Math.cos(a),y+r*Math.sin(a)],q=[x+r*Math.cos(b),y+r*Math.sin(b)];
      backing.push(x,y,z-.16,...p,z-.16,...q,z-.16,...p,z-.16,...q,z-.16,...q,z,...p,z-.16,...q,z,...p,z);
    }
    meshes.push(mesh(backing,[.025,.04,.045]));
    meshes.push(mesh([x-r,y-r,z,x+r,y-r,z,x+r,y+r,z,x-r,y-r,z,x+r,y+r,z,x-r,y+r,z],[1,1,1],[0,0,1,0,1,1,0,0,1,1,0,1]));
    const display=document.createElement('canvas');display.width=display.height=512;
    const ctx=display.getContext('2d');ctx.beginPath();ctx.arc(256,256,254,0,2*Math.PI);ctx.clip();
    const glass=ctx.createLinearGradient(0,0,512,512);glass.addColorStop(0,'#173238');glass.addColorStop(.5,'#07161b');glass.addColorStop(1,'#02090d');ctx.fillStyle=glass;ctx.fillRect(0,0,512,512);
    ctx.textAlign='center';ctx.fillStyle='#65e6d4';ctx.font='500 34px system-ui';ctx.fillText('LCR METER',256,134);
    ctx.strokeStyle='#287a79';ctx.lineWidth=2;ctx.beginPath();ctx.moveTo(116,158);ctx.lineTo(396,158);ctx.stroke();
    ctx.fillStyle='#a7c9cb';ctx.font='26px system-ui';ctx.fillText('R · L · C',256,214);
    ctx.fillStyle='#f1fbfa';ctx.font='600 68px system-ui';ctx.fillText('READY',256,299);
    ctx.fillStyle='#65e6d4';ctx.font='24px system-ui';ctx.fillText('1 kHz  ·  SERIES',256,365);
    const texture=gl.createTexture();gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,texture);gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL,true);gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,display);
    gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.LINEAR);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_S,gl.CLAMP_TO_EDGE);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_T,gl.CLAMP_TO_EDGE);gl.uniform1i(uniforms.uTexture,0);
  }
  const center=data.bounds.map(([lo,hi])=>(lo+hi)/2),extent=Math.hypot(...data.bounds.map(([lo,hi])=>hi-lo));
  gl.uniform3fv(uniforms.uCenter,center);
  let yaw=-.45,pitch=.78,zoom=1.15,width=600,height=400,drag=null;
  function attribute(name,b,size){gl.bindBuffer(gl.ARRAY_BUFFER,b);gl.enableVertexAttribArray(attrs[name]);gl.vertexAttribPointer(attrs[name],size,gl.FLOAT,false,0,0);}
  function render(){
    const c=Math.cos(yaw),s=Math.sin(yaw),cp=Math.cos(pitch),sp=Math.sin(pitch);
    gl.uniformMatrix3fv(uniforms.uRotation,false,[c,s*cp,-s*sp,-s,c*cp,-c*sp,0,sp,cp]);
    const scale=Math.min(width,height)*.9/extent*zoom;gl.uniform3f(uniforms.uScale,2*scale/width,2*scale/height,1/(extent*2));
    gl.clearColor(0,0,0,0);gl.clear(gl.COLOR_BUFFER_BIT|gl.DEPTH_BUFFER_BIT);
    for(const m of meshes){attribute('aPosition',m.positions,3);attribute('aNormal',m.normals,3);attribute('aUV',m.uv,2);gl.uniform3fv(uniforms.uColor,m.color);gl.uniform1i(uniforms.uTextured,m.textured?1:0);gl.drawArrays(gl.TRIANGLES,0,m.count);}
  }
  function resize(){const controls=root.querySelector('.controls');width=root.clientWidth;height=Math.max(180,root.clientHeight-controls.offsetHeight-status.offsetHeight-24);const dpr=Math.min(window.devicePixelRatio||1,2);canvas.width=Math.round(width*dpr);canvas.height=Math.round(height*dpr);canvas.style.width=width+'px';canvas.style.height=height+'px';gl.viewport(0,0,canvas.width,canvas.height);render();}
  function changeZoom(factor){zoom=Math.max(.5,Math.min(3.5,zoom*factor));render();}
  canvas.addEventListener('pointerdown',e=>{drag=[e.clientX,e.clientY];canvas.setPointerCapture(e.pointerId);});
  canvas.addEventListener('pointermove',e=>{if(!drag)return;yaw+=(e.clientX-drag[0])*.009;pitch=Math.max(-Math.PI,Math.min(Math.PI,pitch+(e.clientY-drag[1])*.009));drag=[e.clientX,e.clientY];render();});
  for(const event of ['pointerup','pointercancel','lostpointercapture'])canvas.addEventListener(event,()=>{drag=null;});
  canvas.addEventListener('wheel',e=>{e.preventDefault();changeZoom(Math.exp(-e.deltaY*.001));},{passive:false});
  canvas.addEventListener('keydown',e=>{if(['ArrowLeft','ArrowRight','ArrowUp','ArrowDown'].includes(e.key)){e.preventDefault();yaw+=e.key==='ArrowLeft'?-.12:e.key==='ArrowRight'?.12:0;pitch+=e.key==='ArrowUp'?-.12:e.key==='ArrowDown'?.12:0;render();}if(e.key==='+'||e.key==='=')changeZoom(1.2);if(e.key==='-')changeZoom(1/1.2);});
  root.querySelectorAll('[data-camera]').forEach(button=>button.addEventListener('click',()=>{const mode=button.dataset.camera;if(mode==='in')return changeZoom(1.2);if(mode==='out')return changeZoom(1/1.2);yaw=mode==='iso'?-.45:0;pitch=mode==='top'?0:mode==='bottom'?Math.PI:.78;zoom=1.15;render();}));
  canvas.addEventListener('webglcontextlost',e=>{e.preventDefault();status.textContent='Graphics paused. Reload to restore the model.';});
  canvas.addEventListener('webglcontextrestored',()=>window.location.reload());
  new ResizeObserver(resize).observe(root);resize();
}
