"""Browser-level NUI contract checks using VI:MP's current root and resource shim."""
import argparse
import gzip
import json
import re
from pathlib import Path

from playwright.sync_api import sync_playwright

ROOT_URL = "http://nui.localhost/"
PERSONAL_URL = "http://personal.localhost/preview.html"
HERE = Path(__file__).resolve().parent
SOURCE = HERE.parents[1] / "cli/src/nui.rs"

FIXTURE = """
<script>
window.inbox = [];
window.addEventListener('message', e => inbox.push(e.data));
window.xhr = (url, responseType) => new Promise((resolve, reject) => {
  const request = new XMLHttpRequest();
  request.open('POST', url);
  request.responseType = responseType;
  request.onload = () => resolve({
    status: request.status,
    body: responseType === 'arraybuffer'
      ? new TextDecoder().decode(request.response) : request.response
  });
  request.onerror = reject;
  request.send(JSON.stringify({via:'xhr'}));
});
window.tryParentDom = () => {
  try { return !!parent.document.body; }
  catch (error) { return error.name; }
};
</script>
<input id="editor" aria-label="NUI input">
"""

PERSONAL = """
<!doctype html><script>
window.inbox = [];
window.addEventListener('message', e => inbox.push(e.data));
window.inspect = () => {
  const result = {origin:self.origin, name:typeof GetParentResourceName,
                  native:typeof invokeNative};
  try { localStorage.setItem('private', 'value'); }
  catch (error) { result.storage = error.name; }
  try { void parent.document.body; }
  catch (error) { result.parent = error.name; }
  return result;
};
</script>
"""

# Stub only the native host boundary. Root/shim are the real production scripts.
BOOTSTRAP = """
(() => {
  if (window !== window.top || location.href !== 'http://nui.localhost/') return;
  const host = new EventTarget();
  window.chrome ??= {};
  window.chrome.webview = host;
  window.outbox = [];
  window.ipc = {postMessage: body => outbox.push(JSON.parse(body))};
  window.deliver = data => host.dispatchEvent(new MessageEvent('message', {data}));
})();
"""


def rust_string(src, name):
    pattern = rf'(?m)^const {name}: &str = r(#+)"'
    matches = list(re.finditer(pattern, src))
    if len(matches) != 1:
        raise RuntimeError(f"Expected one Rust raw string named {name}")
    marker = matches[0]
    closing = '"' + marker[1] + ';'
    value, found, _ = src[marker.end():].partition(closing)
    if not found:
        raise RuntimeError(f"Rust raw string {name} has no closing delimiter")
    return value


def resource_url(name):
    return f"https://cfx-nui-{name}/index.html"


def test(browser, root, shim, trace_path=None):
    context = browser.new_context(service_workers="block")
    context.set_default_timeout(5_000)
    context.add_init_script(BOOTSTRAP)
    unknown = []

    def route_handler(route):
        url = route.request.url
        if url == ROOT_URL:
            route.fulfill(content_type="text/html", body=root)
        elif url == PERSONAL_URL:
            route.fulfill(content_type="text/html", body=PERSONAL)
        elif url in [resource_url("alpha"), resource_url("beta")]:
            name = url.removeprefix("https://cfx-nui-").split("/")[0]
            code = shim.replace("__RES__", json.dumps(name), 1)
            route.fulfill(
                content_type="text/html",
                body=f"<!doctype html><html><head><script>{code}</script>"
                     f"</head><body>{FIXTURE}</body></html>",
            )
        elif url == "https://cfx-nui-alpha/assets/data.json":
            route.fulfill(content_type="application/json", body='{"source":"asset"}')
        elif url.endswith("/favicon.ico"):
            route.fulfill(status=204)
        else:
            unknown.append(url)
            route.abort()

    context.route("**/*", route_handler)
    page = context.new_page()
    trace_events, trace_complete = [], []
    if trace_path:
        session = context.new_cdp_session(page)
        session.on("Tracing.dataCollected", lambda data: trace_events.extend(data["value"]))
        session.on("Tracing.tracingComplete", lambda data: trace_complete.append(data))
        session.send("Tracing.start", {
            "categories": "devtools.timeline,blink.user_timing,v8.execute,toplevel",
            "transferMode": "ReportEvents",
        })
    page.goto(ROOT_URL)
    page.wait_for_function("outbox.some(m => m.t === 'root_ready')")

    def deliver(data):
        page.evaluate("data => window.deliver(data)", data)

    def frame(name):
        return page.frame_locator(f'iframe[src="{resource_url(name)}"]')

    def wait_inbox(locator, count):
        locator.locator("html").evaluate(
            "(html, count) => new Promise(ok => {"
            " if (inbox.length >= count) return ok();"
            " const check = () => { if (inbox.length >= count) {"
            " window.removeEventListener('message', check); ok(); }};"
            " window.addEventListener('message', check);"
            " setTimeout(() => { window.removeEventListener('message', check); ok(); }, 4000);"
            "})", count
        )
        return locator.locator("html").evaluate("() => inbox.slice()")

    # Delivery starts during the same JS task as iframe creation: the load event
    # cannot run first. Verify the real queue limit and FIFO after truncation.
    page.evaluate("""([a,b]) => {
       for (const [res,url] of [['alpha',a],['beta',b]]) {
         window.deliver({t:'page',res,url,origin:new URL(url).origin});
       }
       for (let i = 0; i < 260; i++) window.deliver({t:'msg',res:'alpha',data:i});
       window.deliver({t:'msg',res:'beta',data:{initial:'beta'}});
    }""", [resource_url("alpha"), resource_url("beta")])
    alpha, beta = frame("alpha"), frame("beta")
    assert wait_inbox(alpha, 256) == list(range(4, 260)), "bounded FIFO to alpha"
    assert wait_inbox(beta, 1) == [{"initial": "beta"}], "message routed to beta only"
    print("PASS: per-resource message routing and bounded FIFO before DOM ready")

    for name, locator in [("alpha", alpha), ("beta", beta)]:
        html = locator.locator("html")
        assert html.evaluate("() => GetParentResourceName()") == name
        assert html.evaluate("() => isSecureContext && document.compatMode === 'CSS1Compat'")
        assert html.evaluate("() => tryParentDom()") == "SecurityError"
        assert html.evaluate("() => localStorage.getItem('same-key')") is None
        html.evaluate("(_,name) => localStorage.setItem('same-key',name)", name)
    ahtml, bhtml = (locator.locator("html") for locator in [alpha, beta])
    assert ahtml.evaluate("() => localStorage.getItem('same-key')") == "alpha"
    assert bhtml.evaluate("() => localStorage.getItem('same-key')") == "beta"
    for url in ["/assets/data.json", "nui://Alpha/assets/data.json"]:
        assert ahtml.evaluate("(_,url) => fetch(url).then(r=>r.json())", url) == {"source": "asset"}
    print("PASS: standard-mode resource pages, storage/origin isolation and legacy URL rewrite")

    ahtml.evaluate("""() => {
       window.result = fetch('https://alpha/echo', {
         method:'POST', body:JSON.stringify({via:'fetch'})
       }).then(async r => ({status:r.status, body:await r.json()}));
    }""")
    bhtml.evaluate("""() => {
       window.result = xhr('https://cfx-nui-beta/echo', 'arraybuffer');
    }""")
    page.wait_for_function("outbox.filter(m => m.t === 'call').length === 2")
    calls = page.evaluate("outbox.filter(m => m.t === 'call')")
    assert len({call["id"] for call in calls}) == 2, calls
    assert {c["res"]: (c["name"], json.loads(c["body"])) for c in calls} == {
        "alpha": ("echo", {"via": "fetch"}), "beta": ("echo", {"via": "xhr"}),
    }
    for call in reversed(calls):
        deliver({"t": "reply", "id": call["id"], "text": json.dumps({"from": call["res"]})})
    assert ahtml.evaluate("() => result") == {"status": 200, "body": {"from": "alpha"}}
    assert bhtml.evaluate("() => result") == {"status": 200, "body": '{"from": "beta"}'}
    assert wait_inbox(alpha, 256) == list(range(4, 260)), "reply must not be a public page message"
    assert wait_inbox(beta, 1) == [{"initial": "beta"}], "reply must not be a public page message"
    print("PASS: fetch and XHR callbacks with collision-free IDs and out-of-order replies")

    deliver({"t": "ppage", "name": "preview", "url": PERSONAL_URL})
    personal = page.frame_locator(f'iframe[src="{PERSONAL_URL}"]')
    assert personal.locator("html").evaluate("() => inspect()") == {
        "origin": "null", "name": "undefined", "native": "undefined",
        "storage": "SecurityError", "parent": "SecurityError",
    }
    deliver({"t": "pmsg", "name": "preview", "data": {"public": 1}})
    assert wait_inbox(personal, 1) == [{"public": 1}]
    deliver({"t": "pmsg", "name": "preview", "data": {"paused": True}})
    page.locator("iframe.personal").wait_for(state="hidden")
    print("PASS: personal page sandbox, isolated feed and pause")

    deliver({"t": "focus", "res": "alpha", "kb": True, "cursor": True})
    a = page.locator(f'iframe[src="{resource_url("alpha")}"]')
    b = page.locator(f'iframe[src="{resource_url("beta")}"]')
    assert a.evaluate("(el) => getComputedStyle(el).pointerEvents") == "auto"
    assert b.evaluate("(el) => getComputedStyle(el).pointerEvents") == "none"
    assert int(a.evaluate("(el) => getComputedStyle(el).zIndex")) > int(
        b.evaluate("(el) => getComputedStyle(el).zIndex")
    )
    ahtml.evaluate("""() => {
       window.result = fetch('https://alpha/before-restart', {method:'POST'}).then(r=>r.json());
    }""")
    page.wait_for_function("outbox.some(m => m.name === 'before-restart')")
    old_id = page.evaluate("outbox.find(m => m.name === 'before-restart').id")
    deliver({"t": "drop", "res": "alpha"})
    a.wait_for(state="detached")
    deliver({"t": "page", "res": "alpha", "url": resource_url("alpha"),
             "origin": "https://cfx-nui-alpha"})
    assert ahtml.evaluate("() => inbox") == [], "reload must not receive stale messages"
    assert a.evaluate("(el) => getComputedStyle(el).pointerEvents") == "none"
    ahtml.evaluate("""() => {
       window.result = fetch('https://alpha/after-restart', {method:'POST'}).then(r=>r.json());
    }""")
    page.wait_for_function("outbox.some(m => m.name === 'after-restart')")
    new_id = page.evaluate("outbox.find(m => m.name === 'after-restart').id")
    assert new_id != old_id, "a resource restart must not reuse a live root callback ID"
    deliver({"t": "reply", "id": old_id, "text": '{"before":true}'})
    deliver({"t": "reply", "id": new_id, "text": '{"after":true}'})
    assert ahtml.evaluate("() => result") == {"after": True}
    assert ahtml.evaluate("() => inbox") == []
    print("PASS: focused iframe z-order, stop/restart cleanup, and stale per-page callback ignored")
    assert not unknown, f"Unexpected fixture requests: {unknown}"
    if trace_path:
        session.send("Tracing.end")
        # Pump browser events until the browser has flushed the entire trace.
        import time
        deadline = time.monotonic() + 5
        while not trace_complete and time.monotonic() < deadline:
            page.wait_for_timeout(25)
        if not trace_complete or not trace_events:
            raise RuntimeError("Chromium did not complete the synthetic trace")
        opener = gzip.open if trace_path.suffix == ".gz" else open
        with opener(trace_path, "wt", encoding="utf-8") as output:
            json.dump({"traceEvents": trace_events}, output)
        print(f"Saved {len(trace_events)} synthetic browser trace events")
    context.close()



def test_pending_callbacks(browser, root, shim):
    # Narrow production limits and clock durations only in this synthetic browser fixture.
    # Both live code paths are the actual extracted NUI scripts.
    root = root.replace("callLimitPerFrame=128", "callLimitPerFrame=4")
    root = root.replace("CALL_TIMEOUT=30000", "CALL_TIMEOUT=1200")
    shim = shim.replace("localCallLimit=128", "localCallLimit=6")
    shim = shim.replace("DEADLINE=35000", "DEADLINE=2500")
    context = browser.new_context(service_workers="block")
    context.add_init_script(BOOTSTRAP)

    def routes(route):
        url = route.request.url
        if url == ROOT_URL:
            route.fulfill(content_type="text/html", body=root)
        elif url in {resource_url("alpha"), resource_url("beta")}:
            name = "alpha" if url == resource_url("alpha") else "beta"
            route.fulfill(content_type="text/html",
                          body="<script>" + shim.replace("__RES__", json.dumps(name)) + "</script>" + FIXTURE)
        else:
            route.fulfill(status=404)

    context.route("**/*", routes)
    page = context.new_page()
    page.goto(ROOT_URL)
    page.wait_for_function("outbox.some(m=>m.t==='root_ready')")
    for name in ["alpha", "beta"]:
        url = resource_url(name)
        page.evaluate("([res,url])=>window.deliver({t:'page',res,url,origin:new URL(url).origin})", [name, url])
    alpha, beta = [page.frame_locator(f'iframe[src="{resource_url(name)}"]').locator("html")
                   for name in ["alpha", "beta"]]
    alpha.wait_for(state="attached")
    beta.wait_for(state="attached")
    alpha.evaluate("""() => {
       window.settled=[];
       window.stuck=Array.from({length:7}, (_,i)=>fetch('https://alpha/abandoned-'+i,{method:'POST'})
         .then(r=>r.json()).catch(e=>e.name).then(x=>{settled.push(i);return x}));
    }""")
    page.wait_for_function("outbox.filter(m=>m.name?.startsWith('abandoned-')).length >= 4")
    alpha.evaluate("() => Promise.all(stuck.slice(4))")
    assert alpha.evaluate("() => [...settled].sort()") == [4, 5, 6], "only overflow resolves immediately"
    beta.evaluate("""() => {
       window.independent=xhr('https://cfx-nui-beta/other', 'arraybuffer');
    }""")
    page.wait_for_function("outbox.some(m=>m.name==='other')")
    accepted = page.evaluate("outbox.filter(m=>m.name?.startsWith('abandoned-'))")
    assert len(accepted) == 4, "only the four allowed alpha calls reach the native host"
    beta_id = page.evaluate("outbox.find(m=>m.name==='other').id")
    page.evaluate("id=>window.deliver({t:'reply',id,text:'{\"ok\":true}'})", beta_id)
    assert beta.evaluate("() => independent") == {"status": 200, "body": '{"ok":true}'}
    assert alpha.evaluate("() => Promise.all(stuck)") == ["TimeoutError"] * 4 + [{}] * 3
    for call in accepted:
        page.evaluate("id=>window.deliver({t:'reply',id,text:'{\"ignored\":true}'})", call["id"])
    alpha.evaluate("""() => {
       window.after=fetch('https://alpha/recovered',{method:'POST'}).then(r=>r.json());
    }""")
    page.wait_for_function("outbox.some(m=>m.name==='recovered')")
    recovered_id = page.evaluate("outbox.find(m=>m.name==='recovered').id")
    page.evaluate("id=>window.deliver({t:'reply',id,text:'{\"ok\":true}'})", recovered_id)
    assert alpha.evaluate("() => after") == {"ok": True}
    assert alpha.evaluate("() => inbox") == [], "late callbacks must not leak to resource message listeners"
    context.close()
    print("PASS: callback caps, isolated resources, deadline settlement and late/not-reused replies")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--chromium", help="Path to existing Chromium/Chrome; defaults to Playwright Chromium")
    parser.add_argument("--trace", type=Path, help="Save the fixture-only DevTools trace (.json or .json.gz)")
    args = parser.parse_args()
    src = SOURCE.read_text(encoding="utf-8")
    with sync_playwright() as runner:
        browser = runner.chromium.launch(executable_path=args.chromium)
        try:
            print(f"Testing Chromium {browser.version}")
            test(browser, rust_string(src, "ROOT"), rust_string(src, "SHIM"), args.trace)
            test_pending_callbacks(browser, rust_string(src, "ROOT"), rust_string(src, "SHIM"))
        finally:
            browser.close()


if __name__ == "__main__":
    main()
