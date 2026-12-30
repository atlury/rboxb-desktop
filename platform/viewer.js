// All network access terminates at the local endpoint. No page content,
// video files, code or URLs from this browser are forwarded to the server.
"use strict";
(() => {
const $ = s => document.querySelector(s);
const desk = $("#desk"), ctx = desk.getContext("2d",{alpha:false});
const film = $("#film"), video = $("video"), media = $("#media");
const headers = {Authorization:"Bearer "+location.hash.slice(1)};
history.replaceState(null,"","/");
const state = $("#state"), text = new TextDecoder("utf-8",{fatal:true});
const session=new AbortController();
let queued=0, pendingPoint=null, control=false, kind=0, closed=false, queue=Promise.resolve(), frame=0, held=false;
let focused={};
let audio=null, schedule=0, index=0, remote=false, base=0, localURL=null;
const pendingMedia=[];
let paintId=0, creditTimer=0;
function check(b) { if (!b) throw Error("Invalid session"); }
function finish() {
    if (closed) return;
    closed=true; focused={}; session.abort(); control=false; state.textContent="Disconnected";
    cancelAnimationFrame(paintId);clearTimeout(creditTimer);pendingMedia.length=0;
    $("#apps").disabled=$("#play").disabled=true;
    $("#nodes").replaceChildren();$("#title").textContent="";
    ctx.clearRect(0,0,1280,800);
    if (audio) { audio.close();audio=null; }
    remote=false;
    $("#file").disabled=false;
    if (!film.hidden) {
        film.hidden=media.hidden=true;
        film.getContext("2d").clearRect(0,0,film.width,film.height);
        delete film.dataset.frame;
        $("#source").textContent="";
    }
}
function event(code,data="") {
    if (closed) return;
    if (++queued>96) { finish();return; }
    const b=typeof data==="string"?new TextEncoder().encode(data):data;
    const body=new Uint8Array(1+b.length);
    body[0]=code.charCodeAt(0); body.set(b,1);
    queue=queue.then(async()=>{
        if (!closed) check((await fetch("/event",{method:"POST",headers,body,signal:session.signal})).ok);
    }).catch(finish).finally(()=>{queued--;});
    return queue;
}
function ack(code,n) {
    const b=new Uint8Array(4); new DataView(b.buffer).setUint32(0,n); event(code,b);
}
function input(command) { if (control) event("C",command); }
// One view of the focused remote window, independent of browser chrome.
// A queued action can still be refused remotely. Read back the next frame.
window.rbdDesktop=Object.freeze({
    tree:()=>structuredClone(focused),
    click:(version,id)=>{
        const n=focused.controls?.find(c=>c.id===id);
        if(!control||version!==focused.frame||!n?.click||!n.enabled) return false;
        input("click "+version+" "+n.name);
        return true;
    }
});
function controls(tree) {
    focused=tree;
    $("#title").textContent=tree.window?"Window "+tree.window+" · "+tree.frame:"Desktop";
    const list=$("#nodes");list.replaceChildren();
    for (const n of tree.controls||[]) {
        const item=document.createElement(n.click?"button":"output");
        item.textContent=n.name+(n.value===undefined?"":"  "+n.value);
        item.dataset.control=String(n.id);
        if (n.click) {
            item.disabled=!control||!n.enabled;
            item.onclick=()=>window.rbdDesktop.click(tree.frame,n.id);
            if ("checked" in n || "selected" in n) item.setAttribute("aria-pressed",String(n.checked??n.selected));
        }
        const detail=document.createElement("small");
        detail.textContent=n.role+" · "+n.bounds.join(" ")+(n.selected?" · selected":"");
        item.append(detail);list.append(item);
    }
}
$("#apps").onclick=()=>{input("palette");desk.focus();};
$("#tree").onclick=()=>{const a=$("aside");a.hidden=!a.hidden;$("#tree").setAttribute("aria-expanded",String(!a.hidden));};
$("#stop").onclick=async()=>{await event("Q");finish();};
const special={Enter:"key enter",Escape:"key esc",Backspace:"key backspace"," ":"key space",Home:"key home",End:"key end",
    ArrowLeft:"key left",ArrowRight:"key right",ArrowUp:"key up",ArrowDown:"key down",F1:"palette",F2:"deskbar",F3:"tray",PageUp:"previous",PageDown:"next"};
desk.onkeydown=e=>{
    if (!control || e.metaKey || e.isComposing) return;
    const s=e.altKey?({Tab:"alttab",F4:"close"})[e.key]:e.ctrlKey?({s:"save",z:"undo"})[e.key]:
        special[e.key]||(/^[!-~]$/.test(e.key)?"key "+e.key:null);
    if(s){e.preventDefault();input(s);}
};
function point(e) {
    const r=desk.getBoundingClientRect();
    if (!(r.width>0 && r.height>0)) return false;
    const x=Math.max(0,Math.min(1279,Math.floor((e.clientX-r.left)*1280/r.width)));
    const y=Math.max(0,Math.min(799,Math.floor((e.clientY-r.top)*800/r.height)));
    if (!Number.isFinite(x)||!Number.isFinite(y)) return false;
    input("pointer "+x+" "+y);
    return true;
}
desk.onpointerdown=e=>{
    if (!control||e.button!==0||held) return;
    desk.focus();
    if (!point(e)) return;
    desk.setPointerCapture(e.pointerId);held=true;input("down");
};
desk.onpointermove=e=>{
    if(!held||!desk.hasPointerCapture(e.pointerId)) return;
    if(!pendingPoint) requestAnimationFrame(()=>{if(held&&pendingPoint) point(pendingPoint);pendingPoint=null;});
    pendingPoint=e;
};
desk.onpointerup=e=>{if(held&&desk.hasPointerCapture(e.pointerId)){pendingPoint=null;input(point(e)?"up":"cancel");held=false;}};
window.onblur=desk.onlostpointercapture=desk.onpointercancel=()=>{if(held) input("cancel");held=false;pendingPoint=null;};

function closeLocal() {
    video.pause();video.removeAttribute("src");video.load();
    if(localURL) URL.revokeObjectURL(localURL);
    localURL=null;video.hidden=true;
}
$("#file").onchange=e=>{
    const file=e.target.files[0];
    if (!file||remote) return;
    e.target.value="";
    closeLocal();localURL=URL.createObjectURL(file);
    $("#source").textContent="Local · "+file.name;
    media.hidden=video.hidden=false;film.hidden=true;
    video.src=localURL;video.play().catch(()=>{});
};
$("#dismiss").onclick=()=>{
    closeLocal();media.hidden=true;
    if(remote) {event("S");drainMedia();}
    if(audio){audio.close();audio=null;}
};
$("#play").onclick=async()=>{
    if(!kind||closed||remote) return;
    $("#file").disabled=$("#play").disabled=true;
    closeLocal();media.hidden=film.hidden=false;
    if(kind===1){audio??=new AudioContext();audio.resume().catch(finish);}
    $("#source").textContent=kind===1?"Server clip":"Remote renderer";
    remote=true;schedule=0;base=index;event("P");
};
function videoFrame(tag,data) {
    const i=new DataView(data.buffer,data.byteOffset).getUint32(0);
    check(remote && i===index++ && (tag==="M"?kind===1:kind===2));
    const offset=tag==="M"?19204:4;
    check(data.length===offset+172800);
    let clock=()=>performance.now()/1000;
    if(media.hidden){ack("J",i);return;}
    if(tag==="M"){
        // 4800 stereo samples per frame. Schedule audio independently of paints.
        const block=audio.createBuffer(2,4800,48000);
        const pcm=new DataView(data.buffer,data.byteOffset+4,19200);
        for(let channel=0;channel<2;channel++){
            const out=block.getChannelData(channel);
            for(let j=0;j<4800;j++) out[j]=pcm.getInt16(j*4+channel*2,true)/32768;
        }
        const context=audio;
        clock=()=>context.currentTime;
        if(schedule<=clock()) schedule=clock()+0.09;
        const source=audio.createBufferSource();source.buffer=block;source.connect(audio.destination);source.start(schedule);
    } else schedule=Math.max(schedule,clock());
    const when=schedule;schedule+=0.1;
    check(pendingMedia.length<3);
    pendingMedia.push({i,data,offset,clock,when,until:performance.now()+1000});
    if(pendingMedia.length===1) drainMedia();
}
// Credits must be returned once, in issue order, even if animation callbacks
// are suspended. Keep playback paced and discard late or hidden pictures.
function drainMedia() {
    cancelAnimationFrame(paintId);clearTimeout(creditTimer);
    while(!closed && pendingMedia.length){
        const {i,data,offset,clock,when,until}=pendingMedia[0];
        const age=clock()-when;
        if(!media.hidden && age<0 && performance.now()<until){
            if(!document.hidden) paintId=requestAnimationFrame(drainMedia);
            creditTimer=setTimeout(drainMedia,Math.max(10,Math.min(200,Math.ceil(-age*1000))));
            return;
        }
        if(!media.hidden && !document.hidden && age>=0 && age<0.1){
            const image=new ImageData(320,180);
            for(let a=offset,b=0;a<data.length;a+=3,b+=4) {
                image.data[b]=data[a];image.data[b+1]=data[a+1];image.data[b+2]=data[a+2];image.data[b+3]=255;
            }
            film.getContext("2d").putImageData(image,0,0);
            film.dataset.frame=String(i-base+1);
        }
        pendingMedia.shift();
        ack("J",i);
    }
}
document.addEventListener("visibilitychange",drainMedia);
function display(tag,data) {
    if(tag==="H"){
        check(data.length===2);
        control=Boolean(data[0]);kind=data[1];
        $("#apps").disabled=!control;$("#play").hidden=!kind;
        $("#play").textContent=kind===2?"Remote viewport":"Server clip";
    } else if(tag==="R"){
        check(data.length>=8);
        const view=new DataView(data.buffer,data.byteOffset);
        const seq=view.getUint32(0),n=view.getUint32(4);
        check(seq===frame+1&&data.length===8+n+4096000);
        controls(JSON.parse(text.decode(data.subarray(8,8+n))));
        ctx.putImageData(new ImageData(new Uint8ClampedArray(data.buffer,data.byteOffset+8+n,4096000),1280,800),0,0);
        frame=seq;desk.dataset.frame=String(frame);
        state.textContent=(control?"Live":"View only")+" · "+frame;
        ack("A",seq);
    } else if(tag==="M"||tag==="V") videoFrame(tag,data);
    else if(tag==="E"){
        check(data.length===0);
        remote=false;
        $("#source").textContent="Finished";
        $("#play").disabled=kind===2;
        $("#file").disabled=false;
    } else throw Error("Unknown record");
}
async function run(){
    const response=await fetch("/view",{method:"POST",headers,signal:session.signal});
    check(response.ok);const reader=response.body.getReader();
    let data=new Uint8Array(4),i=0,body=false;
    for(;;){
        const {done,value}=await reader.read();if(done) break;
        let j=0;
        while(j<value.length){
            const n=Math.min(data.length-i,value.length-j);
            data.set(value.subarray(j,j+n),i);i+=n;j+=n;
            if(i!==data.length) continue;
            if(body) {
                display(String.fromCharCode(data[0]),data.subarray(1));
                data=new Uint8Array(4);
            } else {
                const length=new DataView(data.buffer).getUint32(0);
                check(length>0&&length<=4161545);data=new Uint8Array(length);
            }
            body=!body;i=0;
        }
    }
}
run().then(finish,finish);
})();
