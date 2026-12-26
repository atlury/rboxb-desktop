"""Optional Chrome/Playwright check. Pipe a newly created test client's URL into --session."""
from pathlib import Path
import re, sys
from playwright.sync_api import sync_playwright, expect

def web(page):
    page.set_content("""
        <p data-rbd="caption">Invoice</p>
        <input data-rbd="qty" type=text autocomplete=off data-rbd-value data-rbd-edit value="4">
        <button type=button data-rbd="add">Add</button>
        <input type=checkbox data-rbd="tax">
        <input type=password data-rbd="secret" data-rbd-value value="ignored">
        <span hidden data-rbd="hidden">Hidden</span>
        <p data-rbd-private><span data-rbd="private">Private</span></p>""")
    page.add_script_tag(path=Path(__file__).resolve().parents[1]/"platform/web-controls.js")
    assert page.evaluate("""()=>{
        const t=rbdWeb.tree();
        if(t.controls.map(c=>c.id).join()!=="caption,qty,add,tax") return false;
        if(!rbdWeb.act(t.frame,"qty","5")||rbdWeb.act(t.frame,"tax")) return false;
        if(rbdWeb.tree().controls[1].value!=="5") return false;
        const f=rbdWeb.tree().frame;
        document.querySelector("button").disabled=true;
        if(rbdWeb.act(f,"add")) return false;
        return rbdWeb.act(rbdWeb.tree().frame,"tax") && rbdWeb.tree().controls[3].checked;
    }""")
    assert page.evaluate("""()=>{
        const b=document.createElement("button");
        b.dataset.rbd="pay";
        b.innerHTML='Pay <span data-rbd-private>$9999</span>';
        document.body.append(b);
        if(JSON.stringify(rbdWeb.tree()).includes("$9999")) return false;
        b.type="button";
        const t=rbdWeb.tree();
        if(JSON.stringify(t).includes("$9999")||t.controls.at(-1).name!=="pay") return false;
        b.innerHTML='Pay <span style="opacity:0">hidden total</span>';
        if(JSON.stringify(rbdWeb.tree()).includes("hidden total")) return false;
        b.setAttribute("aria-label","Pay");
        return !rbdWeb.act(t.frame,"pay") && rbdWeb.tree().controls.at(-1).name==="Pay";
    }""")
    assert page.evaluate("""()=>{
        const t=rbdWeb.tree(), b=document.querySelector("[data-rbd=qty]").cloneNode();
        b.value="q".repeat(4097);
        document.body.prepend(b);
        let rejected=false;
        try { rbdWeb.tree(); } catch { rejected=true; }
        b.remove();
        return rejected && !rbdWeb.act(t.frame,"tax");
    }""")
    print("Opt-in page text, fields, buttons, checkboxes, stale and private controls OK")

def session(page):
    url=sys.stdin.readline().strip()
    assert re.fullmatch(r"http://127\.0\.0\.1:\d+/#\w{64}",url)
    page.goto(url,wait_until="domcontentloaded")
    page.wait_for_selector("#desk[data-frame]")
    assert page.evaluate('rbdWeb.act(rbdWeb.tree().frame,"apps")')
    expect(page.locator("#title")).to_have_text("Desktop")
    page.keyboard.type("deskcalc",delay=80)
    page.keyboard.press("Enter")
    expect(page.locator("#title")).to_contain_text("Window 4 ")
    page.click("#tree")
    for name in ["7","+","5","="]:
        title=page.inner_text("#title")
        page.locator('[data-control="'+name+'"]').click()
        expect(page.locator("#title")).not_to_have_text(title)
    assert page.evaluate('rbdDesktop.tree().controls[0].value==="12" && !rbdDesktop.click("0.0","7")')
    if page.is_visible("#play"):
        page.click("#play")
        page.wait_for_selector("#film[data-frame]")
        page.click("#dismiss")
        expect(page.locator("#source")).to_have_text("Finished",timeout=3000)
        expect(page.locator("#state")).to_contain_text("Live")
        print("Media stop with continued desktop access OK")
    page.click("#stop")
    expect(page.locator("#state")).to_have_text("Disconnected")
    print("Keyboard, named controls, calculation, stale click and disconnect OK")

with sync_playwright() as pw:
    browser=pw.chromium.launch(channel="chrome",chromium_sandbox=True)
    web(browser.new_page())
    if sys.argv[1:]==["--session"]: session(browser.new_page())
    browser.close()
