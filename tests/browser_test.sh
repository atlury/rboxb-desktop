#!/bin/bash
# Optional Chrome check via a local ChromeDriver. Pipe the disposable viewer
# URL on stdin for --session. No shell argument or log contains its fragment.
source "$(dirname "$0")/desktop_io.sh"
use_host
scratch
base= session=
cleanup_browser() {
    if [[ -n $session ]]; then curl -q --noproxy '*' -fsS -X DELETE --max-time 5 "$base/session/$session" >/dev/null || :; fi
    cleanup_test
}
trap 'trap "" HUP INT TERM; cleanup_browser' EXIT
trap 'exit 1' HUP INT TERM
chromedriver --port=0 >"$work/driver" 2>&1 &
background=$!
for ((i=0;i<100;i++)); do
    port=$(sed -nE 's/.*started successfully on port ([0-9]+).*/\1/p' "$work/driver")
    if [[ -n $port ]]; then break; fi
    sleep .1
done
[[ $port =~ ^[0-9]+$ ]] || { cat "$work/driver" >&2; exit 1; }
base=http://127.0.0.1:$port
call() {
    local method=$1 url=$2 payload=${3:-}
    local -a options
    options=(-q --noproxy '*' -fs --max-time 30 -X "$method" -H 'Content-Type: application/json')
    if [[ $method == POST ]]; then
        printf '%s' "$payload" | curl "${options[@]}" --data-binary @- "$base$url"
    else curl "${options[@]}" "$base$url"; fi
}
json() { "$RBD_HOST" json value "$@"; }
quote() { printf '%s' "$1" | "$RBD_HOST" quote; }
session=$(call POST /session '{"capabilities":{"alwaysMatch":{"browserName":"chrome","pageLoadStrategy":"eager","goog:chromeOptions":{"args":["--headless=new","--window-size=1600,1000"]}}}}' | json sessionId)
[[ $session =~ ^[A-Za-z0-9-]+$ ]]
post() { call POST "/session/$session/$1" "$2"; }
navigate() { post url "{\"url\":$(quote "$1")}" >/dev/null; }
evaluate() {
    local js
    js=$(quote "$1")
    [[ $(post execute/sync "{\"script\":$js,\"args\":[]}" | json) == true ]]
}
find_element() {
    local selector
    selector=$(quote "$1") || return
    post element "{\"using\":\"css selector\",\"value\":$selector}" | json element-6066-11e4-a52e-4f735466cecf
}
element() {
    local result end=$((SECONDS+30))
    while ((SECONDS<end)); do
        if result=$(find_element "$1") && [[ $result =~ ^[a-zA-Z0-9.-]+$ ]]; then printf '%s' "$result"; return; fi
        sleep .05
    done
    return 1
}
get_element() { call GET "/session/$session/element/$(element "$1")/$2" | json; }
visible() { [[ $(get_element "$1" displayed) == true ]]; }
wait_visible() {
    local end=$((SECONDS+30))
    until visible "$1"; do ((SECONDS<end)); sleep .05; done
}
click() { post "element/$(element "$1")/click" '{}' >/dev/null; }
expect_text() {
    local value end=$((SECONDS+${4:-5}))
    while ((SECONDS<end)); do
        value=$(get_element "$1" property/textContent)
        case $2 in
            equals) if [[ $value == "$3" ]]; then return; fi ;;
            includes) if [[ $value == *"$3"* ]]; then return; fi ;;
            changed) if [[ $value != "$3" ]]; then return; fi ;;
        esac
        sleep .05
    done
    printf 'Expected %s %s %s, got %s\n' "$1" "$2" "$3" "$value" >&2
    exit 1
}
key() {
    local action
    printf -v action '{"actions":[{"type":"key","id":"keys","actions":[{"type":"keyDown","value":"%s"},{"type":"keyUp","value":"%s"}]}]}' "$1" "$1"
    post actions "$action" >/dev/null
}
# These are the browser API assertions from the original page fixture.
cat >"$work/check.html" <<'HTML'
        <p data-rbd="caption">Invoice</p>
        <input data-rbd="qty" type=text autocomplete=off data-rbd-value data-rbd-edit value="4">
        <button type=button data-rbd="add">Add</button>
        <input type=checkbox data-rbd="tax">
        <input type=password data-rbd="secret" data-rbd-value value="ignored">
        <span hidden data-rbd="hidden">Hidden</span>
        <p data-rbd-private><span data-rbd="private">Private</span></p>
<script>
HTML
cat "$test_dir/../platform/web-controls.js" >>"$work/check.html"
echo '</script>' >>"$work/check.html"
navigate "file://$work/check.html"
evaluate "$(cat <<'BROWSER'
        const t=rbdWeb.tree();
        if(t.controls.map(c=>c.id).join()!=="caption,qty,add,tax") return false;
        if(!rbdWeb.act(t.frame,"qty","5")||rbdWeb.act(t.frame,"tax")) return false;
        if(rbdWeb.tree().controls[1].value!=="5") return false;
        const f=rbdWeb.tree().frame;
        document.querySelector("button").disabled=true;
        if(rbdWeb.act(f,"add")) return false;
        return rbdWeb.act(rbdWeb.tree().frame,"tax") && rbdWeb.tree().controls[3].checked;
BROWSER
)"
evaluate "$(cat <<'BROWSER'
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
BROWSER
)"
evaluate "$(cat <<'BROWSER'
        const t=rbdWeb.tree(), b=document.querySelector("[data-rbd=qty]").cloneNode();
        b.value="q".repeat(4097);
        document.body.prepend(b);
        let rejected=false;
        try { rbdWeb.tree(); } catch { rejected=true; }
        b.remove();
        return rejected && !rbdWeb.act(t.frame,"tax");
BROWSER
)"
echo 'Opt-in page text, fields, buttons, checkboxes, stale and private controls OK'
if [[ $# == 1 && $1 == --session ]]; then
    IFS= read -r url
    [[ $url =~ ^http://127\.0\.0\.1:[0-9]+/#[A-Za-z0-9_]{64}$ ]]
    navigate "$url"
    unset url
    wait_visible '#desk[data-frame]'
    evaluate 'return rbdWeb.act(rbdWeb.tree().frame,"apps")'
    expect_text '#title' equals Desktop
    for ch in d e s k c a l c; do key "$ch"; sleep .08; done
    key '\ue007'
    expect_text '#title' includes 'Window 4 '
    click '#tree'
    for name in 7 + 5 =; do
        title=$(get_element '#title' property/innerText)
        click "[data-control=\"$name\"]"
        expect_text '#title' changed "$title"
    done
    evaluate 'return rbdDesktop.tree().controls[0].value==="12" && !rbdDesktop.click("0.0","7")'
    if visible '#play'; then
        # Simulate an inactive tab whose animation callbacks stop arriving.
        evaluate 'window.savedPaint=window.requestAnimationFrame;window.requestAnimationFrame=()=>0;return true'
        click '#play'
        wait_visible '#film[data-frame]'
        click '#dismiss'
        expect_text '#source' equals Finished 3
        evaluate 'window.requestAnimationFrame=window.savedPaint;delete window.savedPaint;return true'
        expect_text '#state' includes Live
        echo 'Media stop with continued desktop access OK'
    fi
    click '#stop'
    expect_text '#state' equals Disconnected
    echo 'Keyboard, named controls, calculation, stale click and disconnect OK'
fi
