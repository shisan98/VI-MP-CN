// Put in every resource page, after SHIM (nui.rs). Two things a browser does outside its page, which a page drawn in the
// game's frame would lose (only the page's own window is in the picture, and it is off the screen):
// - the list of a <select>, which Windows shows in a window of its own;
// - HTML drag and drop (`draggable`), which Windows runs on the real mouse, over a game that is no place to drop on.
// Both are done here inside the page, with the events a page expects.
(function () {
    'use strict';
    // The first listeners of the page: a message of ours never reaches its own.
    const on = (types, fn, target = window) => types.split(' ').forEach(t => target.addEventListener(t, fn, { capture: true, passive: false }));
    const swallow = e => { e.preventDefault(); e.stopImmediatePropagation(); };
    const css = (el, style) => (Object.assign(el.style, style), el);

    // A layer over everything in the page. Its shadow root keeps the page's CSS out. `near`: a modal dialog leaves what
    // is outside it without mouse, so the layer goes in the one this is in.
    function layer(near, style) {
        const host = document.createElement('div');
        host.style.cssText = 'all:initial;position:fixed;inset:auto;left:0;top:0;margin:0;padding:0;border:0;overflow:visible;background:none';
        css(host, style);
        host.popover = 'manual';
        const root = host.attachShadow({ mode: 'closed' });
        (near.closest('dialog:modal') || document.documentElement).append(host);
        host.showPopover();
        return { host, root };
    }

    // ---- the list of a <select> ----------------------------------------------------------------------------------
    let list = null, typed = '', typedAt = 0;
    const keysDown = new Set(); // keys the list took: their release is not the page's either

    const drops = s => s instanceof HTMLSelectElement && !s.multiple && s.size <= 1 && !s.matches(':disabled') &&
        getComputedStyle(s).appearance !== 'base-select'; // that one is drawn in the page already
    const selectOf = e => e.composedPath().find(n => n instanceof HTMLSelectElement);

    const rgba = color => {
        const c = document.createElement('canvas').getContext('2d', { willReadFrequently: true });
        c.fillStyle = color;
        c.fillRect(0, 0, 1, 1);
        return c.getImageData(0, 0, 1, 1).data;
    };

    function openList(select) {
        closeList();
        const s = getComputedStyle(select), box = select.getBoundingClientRect();
        const scale = select.offsetWidth ? box.width / select.offsetWidth : 1; // a page scaled with a transform
        const { host, root } = layer(select, {});
        const [r, g, b] = rgba(s.color);
        // A see-through select takes a background its text can be read on.
        const base = r * 0.3 + g * 0.59 + b * 0.11 > 140 ? '#1e1e1e' : '#ffffff';
        const panel = css(document.createElement('div'), {
            boxSizing: 'border-box', overflowY: 'auto', overscrollBehavior: 'contain', scrollbarWidth: 'thin', cursor: 'default', userSelect: 'none',
            font: s.font, fontSize: parseFloat(s.fontSize) * scale + 'px', letterSpacing: s.letterSpacing, textAlign: 'start',
            direction: s.direction, color: s.color, background: `linear-gradient(${s.backgroundColor}, ${s.backgroundColor}) ${base}`,
            border: '1px solid color-mix(in srgb, currentColor 35%, transparent)', borderRadius: '4px', boxShadow: '0 4px 12px rgba(0,0,0,.45)',
        });
        const rows = [];
        const add = (parent, inGroup, groupOff) => {
            for (const el of parent.children) {
                const own = getComputedStyle(el);
                if (el.hidden || own.display === 'none') continue;
                if (el instanceof HTMLHRElement) {
                    panel.append(css(document.createElement('div'), { height: '1px', margin: '4px 0', background: 'currentColor', opacity: '.3' }));
                    continue;
                }
                const group = el instanceof HTMLOptGroupElement;
                if (!group && !(el instanceof HTMLOptionElement)) continue;
                const off = groupOff || el.disabled;
                const row = css(document.createElement('div'), {
                    padding: `.25em ${inGroup ? '1.5em' : '.6em'}`, minHeight: '1.2em', whiteSpace: 'pre', overflow: 'hidden', textOverflow: 'ellipsis',
                    color: own.color, backgroundColor: own.backgroundColor, fontWeight: own.fontWeight, opacity: off ? '.5' : '',
                });
                row.textContent = group ? el.label : el.label || el.text;
                panel.append(row);
                if (group) add(el, true, off);
                else rows.push({ row, option: el, off, back: own.backgroundColor });
            }
        };
        add(select, false, false);
        root.append(panel);
        list = { select, host, root, panel, rows, scale, at: -1, moved: false, frame: 0 };
        place();
        mark(rows.findIndex(o => o.option.selected), true);
        const follow = () => {
            if (!list || list.host !== host) return;
            // The menu it is in went away, or another program's window: the list goes too.
            if (!select.isConnected || !select.checkVisibility({ visibilityProperty: true, opacityProperty: true }) || !drops(select)) return closeList();
            place();
            list.frame = requestAnimationFrame(follow);
        };
        list.frame = requestAnimationFrame(follow);
    }

    // Under its select, or over it where there is more room, and inside the page.
    function place() {
        const { select, host, panel } = list, r = select.getBoundingClientRect();
        const key = [r.left, r.top, r.right, r.bottom, innerWidth, innerHeight].join();
        if (key === list.key) return;
        list.key = key;
        const below = innerHeight - r.bottom - 4, above = r.top - 4;
        css(panel, { minWidth: r.width + 'px', maxWidth: innerWidth + 'px', maxHeight: 'none' });
        const wanted = Math.min(panel.offsetHeight, 480 * list.scale), up = wanted > below && above > below;
        panel.style.maxHeight = Math.max(40, Math.min(wanted, up ? above : below)) + 'px';
        css(host, {
            left: Math.max(0, Math.min(r.left, innerWidth - panel.offsetWidth)) + 'px',
            top: Math.max(0, up ? r.top - panel.offsetHeight : r.bottom) + 'px',
        });
    }

    function mark(at, reveal) {
        const was = list.rows[list.at], now = list.rows[at];
        if (was) was.row.style.background = was.back;
        list.at = at;
        if (!now) return;
        now.row.style.background = `linear-gradient(color-mix(in srgb, currentColor 22%, transparent) 0 0) ${now.back}`;
        if (reveal) now.row.scrollIntoView({ block: 'nearest' });
    }

    function closeList() {
        if (!list) return;
        cancelAnimationFrame(list.frame);
        list.host.remove();
        list = null;
    }

    function choose(at) {
        const { select, rows } = list, o = rows[at];
        closeList();
        if (!o || o.off || !o.option.isConnected || o.option.index === select.selectedIndex) return;
        select.selectedIndex = o.option.index;
        select.dispatchEvent(new Event('input', { bubbles: true, composed: true }));
        select.dispatchEvent(new Event('change', { bubbles: true }));
    }

    // The next row from `at` that can be chosen, `by` rows away; the last one there is when it runs out.
    function step(at, by) {
        const way = Math.sign(by);
        let best = list.at;
        for (let i = at + way, left = Math.abs(by); i >= 0 && i < list.rows.length && left > 0; i += way)
            if (!list.rows[i].off) best = i, --left;
        mark(best, true);
    }

    function search(letter) {
        const now = performance.now();
        typed = now - typedAt > 1000 ? letter : typed + letter;
        typedAt = now;
        const one = [...typed].every(c => c === typed[0]); // the same letter again: the next one that starts with it
        const text = (one ? typed[0] : typed).toLowerCase(), n = list.rows.length;
        for (let i = 0; i < n; ++i) {
            const at = (Math.max(list.at, 0) + i + (one ? 1 : 0)) % n, o = list.rows[at];
            if (!o.off && o.row.textContent.trim().toLowerCase().startsWith(text)) return mark(at, true);
        }
    }

    const rowAt = e => {
        const hit = list.root.elementFromPoint(e.clientX, e.clientY);
        return list.rows.findIndex(o => o.row === hit);
    };

    on('keydown', e => {
        if (drag && e.key === 'Escape') {
            keysDown.add(e.code);
            swallow(e);
            return endDrag(e, true);
        }
        if (!list) {
            const select = selectOf(e);
            if (!e.isTrusted || !drops(select)) return;
            const arrow = e.key === 'ArrowDown' || e.key === 'ArrowUp';
            if (e.key !== 'F4' && !(e.key === ' ' && !e.ctrlKey) && !(e.altKey && arrow)) return;
            e.preventDefault();
            return openList(select);
        }
        keysDown.add(e.code);
        swallow(e);
        if (e.key === 'Escape' || e.key === 'F4' || (e.altKey && e.key === 'ArrowUp')) closeList();
        else if (e.key === 'Enter' || e.key === 'Tab' || (e.key === ' ' && performance.now() - typedAt > 1000)) choose(list.at);
        else if (e.key === 'ArrowDown' || e.key === 'ArrowRight') step(list.at, 1);
        else if (e.key === 'ArrowUp' || e.key === 'ArrowLeft') step(list.at, -1);
        else if (e.key === 'PageDown') step(list.at, 10);
        else if (e.key === 'PageUp') step(list.at, -10);
        else if (e.key === 'Home') step(-1, 1);
        else if (e.key === 'End') step(list.rows.length, -1);
        else if (e.key.length === 1 && !e.ctrlKey && !e.altKey && !e.metaKey) search(e.key);
    });
    on('keypress', e => { if (list || keysDown.has(e.code)) swallow(e); });
    on('keyup', e => { if (keysDown.delete(e.code)) swallow(e); });
    on('blur', e => { if (e.target === window) { closeList(); keysDown.clear(); if (drag) endDrag(null, true); } });

    on('mousedown', e => {
        unclick = false;
        if (list) {
            if (e.target === list.host) {
                // The list's scroll bar is no row: it moves as Windows has it.
                if (rowAt(e) >= 0) e.preventDefault();
                return e.stopImmediatePropagation();
            }
            const same = selectOf(e) === list.select;
            closeList();
            if (same) return e.preventDefault();
        }
        const select = selectOf(e);
        if (!e.isTrusted || e.button !== 0 || !drops(select)) return;
        e.preventDefault(); // Windows' list. The page still gets the press.
        select.focus({ preventScroll: true });
        openList(select);
    });
    on('mouseup', e => {
        if (!list || e.target !== list.host) return;
        swallow(e);
        const at = rowAt(e);
        // The release of the press that opened it counts only if the mouse went to a row meanwhile.
        if (e.button === 0 && at >= 0 && !list.rows[at].off) {
            unclick = true;
            choose(at);
        }
    });
    on('mousemove', e => {
        if (!list || e.target !== list.host) return;
        const at = rowAt(e);
        if (at >= 0 && at !== list.at && !list.rows[at].off) mark(at, false);
    });
    // What happens on the list is not the page's (a press outside a menu closes many a menu).
    on('pointerdown pointerup pointermove pointerover pointerout pointerenter pointerleave mousemove mouseover mouseout mouseenter mouseleave ' +
        'click dblclick auxclick contextmenu wheel', e => {
        if (list && e.target === list.host) e.stopImmediatePropagation();
    });

    const showPicker = HTMLSelectElement.prototype.showPicker;
    if (showPicker) HTMLSelectElement.prototype.showPicker = function () { return drops(this) ? openList(this) : showPicker.call(this); };

    // ---- drag and drop -------------------------------------------------------------------------------------------
    let drag = null;
    let unclick = false; // the click after a drag or a choice is not the page's

    const deepest = (x, y) => {
        let el = document.elementFromPoint(x, y);
        for (let in_; el && el.shadowRoot && (in_ = el.shadowRoot.elementFromPoint(x, y)) && in_ !== el;) el = in_;
        return el;
    };
    const EFFECTS = ['none', 'copy', 'copyLink', 'copyMove', 'link', 'linkMove', 'move', 'all', 'uninitialized'];
    const allows = (allowed, effect) => allowed === 'all' || allowed === 'uninitialized' || allowed.toLowerCase().includes(effect);

    // A DataTransfer the page can fill and read. One made by a script ignores the effects and the image: ours are kept here.
    function transfer(from) {
        const data = new DataTransfer(), kept = { allowed: 'uninitialized', effect: 'none', image: null };
        for (const type of from ? from.types : []) if (type !== 'Files') data.setData(type, from.getData(type));
        Object.defineProperties(data, {
            effectAllowed: { get: () => kept.allowed, set: v => { if (EFFECTS.includes(v)) kept.allowed = v; } },
            dropEffect: { get: () => kept.effect, set: v => { if (['none', 'copy', 'link', 'move'].includes(v)) kept.effect = v; } },
            setDragImage: { value: (el, x, y) => { kept.image = { el, x: +x || 0, y: +y || 0 }; } },
        });
        return { data, kept };
    }

    // False: the page refused it (for a dragover, that it takes the drop).
    function tell(type, target, at, relatedTarget = null) {
        return target.dispatchEvent(new DragEvent(type, {
            bubbles: true, composed: true, cancelable: !['dragleave', 'dragend'].includes(type), view: window, relatedTarget, dataTransfer: drag.data,
            clientX: at.clientX, clientY: at.clientY, screenX: at.screenX, screenY: at.screenY, buttons: at.buttons, button: 0,
            ctrlKey: at.ctrlKey, shiftKey: at.shiftKey, altKey: at.altKey, metaKey: at.metaKey,
        }));
    }

    // The picture under the mouse: a copy of the element as it looks now, for the page's CSS does not reach the layer.
    function picture(el) {
        if (el instanceof HTMLImageElement && !el.isConnected) return el.cloneNode();
        const copy = el.cloneNode(true), from = [el, ...el.querySelectorAll('*')], to = [copy, ...copy.querySelectorAll('*')];
        if (from.length > 300) {
            const box = el.getBoundingClientRect();
            return css(document.createElement('div'), { width: box.width + 'px', height: box.height + 'px', border: '2px dashed #fff', boxSizing: 'border-box' });
        }
        from.forEach((f, i) => {
            if (!to[i].style) return;
            const s = getComputedStyle(f);
            for (const name of s) to[i].style.setProperty(name, s.getPropertyValue(name));
            css(to[i], { transition: 'none', animation: 'none' });
            if (f instanceof HTMLCanvasElement && f.width && f.height) to[i].getContext('2d')?.drawImage(f, 0, 0);
        });
        return css(copy, { position: 'static', inset: 'auto', margin: '0', transform: 'none' });
    }

    on('dragstart', e => {
        if (!e.isTrusted) return;
        // Windows never starts one of its own.
        swallow(e);
        const from = e.composedPath()[0];
        const source = e.composedPath().find(n => n instanceof HTMLElement && n.draggable);
        if (drag || !source || !(from instanceof Element)) return; // selected text: nothing to drag in a game's menu
        const { data, kept } = transfer(e.dataTransfer);
        drag = { source, data, kept, over: null, effect: 'none', at: e, timer: 0, ghost: null };
        if (!tell('dragstart', from, e)) return void (drag = null);
        const box = source.getBoundingClientRect(), image = kept.image;
        const el = image && image.el instanceof Element ? image.el : source;
        const { host, root } = layer(source, { pointerEvents: 'none', opacity: '.75', willChange: 'transform' });
        host.inert = true; // the mouse goes through the whole of it
        const shown = picture(el), own = el.getBoundingClientRect(), k = el.offsetWidth ? own.width / el.offsetWidth : 1;
        root.append(shown);
        if (k !== 1) css(host, { zoom: k });
        drag.ghost = { host, k, x: image ? image.x : e.clientX - box.left, y: image ? image.y : e.clientY - box.top };
        moveGhost(e);
        source.dispatchEvent(new PointerEvent('pointercancel', { bubbles: true, composed: true, pointerId: 1, pointerType: 'mouse', isPrimary: true }));
        // A page that waits over a place is asked again and again, as Windows does.
        drag.timer = setInterval(() => hover(drag.at), 50);
    });

    function moveGhost(at) {
        const { host, k, x, y } = drag.ghost;
        host.style.transform = `translate(${(at.clientX - x) / k}px,${(at.clientY - y) / k}px)`;
    }

    function hover(at) {
        const d = drag;
        tell('drag', d.source, at);
        const over = deepest(at.clientX, at.clientY);
        if (drag !== d) return;
        const fallback = () => ({ uninitialized: 'copy', all: 'copy' })[d.kept.allowed] ||
            ['move', 'copy', 'link'].find(f => d.kept.allowed !== 'none' && allows(d.kept.allowed, f)) || 'none';
        if (over !== d.over) {
            const was = d.over;
            d.over = over;
            d.kept.effect = fallback();
            if (over) tell('dragenter', over, at, was);
            if (was && was.isConnected && drag === d) tell('dragleave', was, at, over);
        }
        if (drag !== d) return;
        d.kept.effect = fallback();
        const taken = !!over && !tell('dragover', over, at);
        d.effect = taken && allows(d.kept.allowed, d.kept.effect) ? d.kept.effect : 'none';
    }

    function endDrag(e, cancelled) {
        const at = e && e.clientX !== undefined ? e : drag.at, d = drag;
        if (!cancelled) hover(at);
        if (drag !== d) return;
        clearInterval(d.timer);
        d.ghost.host.remove();
        if (cancelled) d.effect = 'none';
        d.kept.effect = d.effect;
        try {
            if (d.over && d.over.isConnected) tell(d.effect === 'none' ? 'dragleave' : 'drop', d.over, at);
            d.kept.effect = d.effect;
            tell('dragend', d.source, at);
        } finally {
            drag = null;
            unclick = true;
        }
    }

    // While something is dragged the page gets no mouse, as with Windows' own.
    on('mousemove', e => {
        if (!drag || !e.isTrusted) return;
        swallow(e);
        if (!(e.buttons & 1)) return endDrag(e, true); // released where nobody saw it
        drag.at = e;
        moveGhost(e);
        hover(e);
    });
    on('mouseup', e => {
        if (!drag || !e.isTrusted) return;
        swallow(e);
        if (e.button === 0) endDrag(e, false);
    });
    on('pointermove pointerup pointerover pointerout pointerenter pointerleave mouseover mouseout mouseenter mouseleave contextmenu', e => {
        if (drag && e.isTrusted) e.stopImmediatePropagation();
    });
    on('click', e => {
        if (!unclick || !e.isTrusted || e.detail === 0) return;
        unclick = false;
        swallow(e);
    });
})();
