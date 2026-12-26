// Optional first-party page adapter. No network, cross-frame access or polling.
// Only the page can identify which strings are safe for its caller to see.
"use strict";
window.rbdWeb=(()=>{
    let epoch=0, saved;
    const excluded="[data-rbd-private],[hidden],[inert],[aria-hidden=true]";
    function collect() {
        const items=new Map(), ids=new Set();
        for(const el of document.querySelectorAll("[data-rbd]")){
            const id=el.dataset.rbd;
            if(el.closest(excluded)) continue;
            if(!el.checkVisibility({opacityProperty:true,visibilityProperty:true})) continue;
            const r=el.getBoundingClientRect();
            const x=Math.max(0,r.left),y=Math.max(0,r.top);
            const w=Math.min(innerWidth,r.right)-x,h=Math.min(innerHeight,r.bottom)-y;
            if(w<=0||h<=0||!el.contains(document.elementFromPoint(x+w/2,y+h/2))) continue;
            const field=el.matches("input[type=text],input[type=search],textarea") && el.autocomplete==="off";
            const toggle=el.matches("input[type=checkbox]");
            const button=el.matches("button[type=button]");
            const label=el.matches("span,output,p") && !el.childElementCount;
            if(!(field||toggle||button||label)) continue;
            if(!/^[A-Za-z][A-Za-z0-9_.-]{0,63}$/.test(id)||ids.has(id)||ids.size>=128)
                throw Error("Invalid control IDs or too many controls");
            ids.add(id);
            const enabled=!el.matches(":disabled")&&!el.closest("[aria-disabled=true]");
            // innerText includes nested private content. Use the public ID or
            // explicit accessible name for buttons containing excluded elements.
            const readable=label||(button&&!el.childElementCount&&!el.querySelector(excluded));
            const name=(el.getAttribute("aria-label")||(readable?el.innerText:id)).slice(0,256);
            const node={id,name,role:field?"field":toggle?"checkbox":button?"button":"label",
                bounds:[x,y,w,h].map(Math.round),enabled,click:enabled&&(button||toggle)};
            if(toggle) node.checked=el.checked;
            if(field&&el.hasAttribute("data-rbd-value")){
                if(el.value.length>4096) continue;
                node.value=el.value;
                node.edit=enabled&&!el.readOnly&&el.hasAttribute("data-rbd-edit");
            }
            items.set(id,{el,node});
        }
        return items;
    }
    function tree(){
        saved=null; // A failed observation also invalidates the old action.
        saved=collect();
        return {frame:++epoch,controls:Array.from(saved.values(),v=>({...v.node,bounds:[...v.node.bounds]}))};
    }
    function act(frame,id,text){
        const old=saved?.get(id);
        saved=null;
        if(!old||frame!==epoch) return false;
        const item=collect().get(id);
        if(!item||old.el!==item.el||JSON.stringify(old.node)!==JSON.stringify(item.node)) return false;
        const {el,node}=item;
        if(text===undefined&&node.click) el.click();
        else if(node.edit&&typeof text==="string"&&text.length<=4096&&(el.maxLength<0||text.length<=el.maxLength)
                && !/[\r\0]/.test(text) && (el.tagName==="TEXTAREA"||!text.includes("\n"))){
            el.value=text;
            el.dispatchEvent(new Event("input",{bubbles:true}));
        } else return false;
        return true;
    }
    return Object.freeze({tree,act});
})();
