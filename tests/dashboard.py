"""Exercise the real dashboard, a live FFmpeg receiver and a read-only tab."""
import subprocess as sp
import sys
from contextlib import ExitStack

from playwright.sync_api import expect, sync_playwright

from playback import stop


def exercise(page, context, url, stack):
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.on("console", lambda message: print(message.text) if message.type == "error" else None)
    page.goto(url, wait_until="domcontentloaded")
    page.locator("#demo").click()
    expect(page.locator(".state.ready")).to_be_visible()
    page.locator("[data-action=ffplay]").click()
    endpoint = page.locator(".endpoint code").inner_text()
    page.wait_for_function("async url => (await navigator.clipboard.readText()).endsWith(url)", arg=endpoint)
    receiver = sp.Popen(["ffmpeg", "-nostdin", "-loglevel", "error", "-rtsp_transport", "tcp",
                           "-i", endpoint, "-f", "null", "-"])
    stack.callback(stop, receiver)
    expect(page.locator(".state.live")).to_be_visible()
    monitor = context.new_page()
    monitor.goto(url + "/monitor", wait_until="domcontentloaded")
    expect(monitor.locator(".state.live")).to_be_visible()
    expect(monitor.locator(".controls")).to_be_hidden()
    page.bring_to_front()

    # Build up a real trace to illustrate partial loss, a blackout, then recovery.
    for every, duration in [("3", "5000"), ("1", "3000")]:
        page.wait_for_timeout(5600)
        page.locator(".kind").select_option(every)
        page.locator(".duration").select_option(duration)
        page.locator("[data-action=fault]").click()
        expect(page.locator(".state.fault")).to_be_visible()
        expect(monitor.locator(".state.fault")).to_be_visible()
        expect(page.locator(".state.live")).to_be_visible(timeout=9000)
    page.wait_for_timeout(11300)
    assert receiver.poll() is None
    assert float(page.locator('[data-value="output"]').inner_text()) > 0
    assert int(page.locator('[data-value="drop"]').inner_text()) > 0
    assert page.locator("article img").evaluate("img => img.naturalWidth") == 320
    page.mouse.move(2, 2)
    page.screenshot(path="dashboard.png", full_page=True)
    page.locator("[data-action=toggle]").click()
    expect(monitor.locator(".state.stopped")).to_be_visible()
    receiver.wait(timeout=6)
    page.locator("[data-action=toggle]").click()
    expect(page.locator(".state.ready")).to_be_visible()

    page.set_viewport_size({"width": 375, "height": 800})
    assert page.evaluate("document.documentElement.scrollWidth") <= 375
    page.locator("#new").click()
    page.locator("[name=resolution]").select_option("1280x720")
    page.locator("button[type=submit]").click()
    expect(monitor.locator("article")).to_have_count(2)
    page.on("dialog", lambda dialog: dialog.accept())
    page.locator("[data-action=delete]").first.click()
    expect(monitor.locator("article")).to_have_count(1)
    assert not errors, errors


if __name__ == "__main__":
    with ExitStack() as stack:
        app = sp.Popen([sys.argv[1], "--headless", "--http-port", "0", "--rtsp-port", "0"],
                       stdout=sp.PIPE, text=True)
        stack.callback(stop, app)
        address = app.stdout.readline().strip().split()[1]
        pw = stack.enter_context(sync_playwright())
        browser = pw.chromium.launch(channel="chrome")
        stack.callback(browser.close)
        ctx = browser.new_context(viewport={"width": 1220, "height": 865},
                                  permissions=["clipboard-write", "clipboard-read"])
        tab = ctx.new_page()
        tab.set_default_timeout(6500)
        try:
            exercise(tab, ctx, address, stack)
        except Exception:
            tab.screenshot(path="failure.png", full_page=True)
            raise
        print("Live dashboard, clipboard, monitor, recovery and 375px layout passed")
