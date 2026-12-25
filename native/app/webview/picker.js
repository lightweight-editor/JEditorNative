// 讓使用者在網頁上點一個元素。在自己的 JavaScript 世界執行，網頁的程式看不到也改不了它。
// Lets the user click an element on the page. It runs in a JavaScript world of its own, out of the page's sight and reach.
(() => {
    const MAX_TEXT = 300;
    const MAX_HTML = 3000;
    const MAX_ATTRIBUTE = 200;
    const MAX_CLASSES = 3;
    const MAX_COPIED = 2000;
    const STYLES = ['display', 'position', 'margin', 'padding', 'gap', 'font-family', 'font-size', 'font-weight', 'line-height', 'color', 'background-color', 'border', 'border-radius'];
    const SWALLOWED = ['pointerdown', 'pointerup', 'mousedown', 'mouseup', 'dblclick', 'auxclick', 'contextmenu', 'touchstart', 'touchend'];

    if (window.jePicker) {
        window.jePicker.stop();
    }
    let hovered = null;
    let answer = '';
    let picking = true;
    // 透過 CSSOM 設定，網頁的 CSP 不會擋 / Set through the CSSOM, which a page's CSP does not block.
    const frame = document.createElement('div');
    Object.assign(frame.style, {
        all: 'initial', position: 'fixed', zIndex: '2147483647', pointerEvents: 'none', boxSizing: 'border-box',
        border: '2px solid #4c9ffe', background: 'rgba(76, 159, 254, 0.18)', display: 'none',
    });
    document.documentElement.appendChild(frame);

    const cut = (text, limit) => (text.length > limit ? text.slice(0, limit) + '…' : text);

    const place = () => {
        const shown = hovered && hovered.isConnected;
        frame.style.display = shown ? 'block' : 'none';
        if (shown) {
            const box = hovered.getBoundingClientRect();
            Object.assign(frame.style, {left: box.left + 'px', top: box.top + 'px', width: box.width + 'px', height: box.height + 'px'});
        }
    };

    const elementAt = (event) => {
        let found = document.elementFromPoint(event.clientX, event.clientY);
        while (found && found.shadowRoot) {
            const inner = found.shadowRoot.elementFromPoint(event.clientX, event.clientY);
            if (!inner || inner === found) {
                break;
            }
            found = inner;
        }
        return found;
    };

    // 從元素往上加，直到只有它符合 / Goes up from the element until nothing else matches.
    const selectorOf = (element) => {
        const scope = element.getRootNode();
        const unique = (selector) => scope.querySelectorAll(selector).length === 1;
        const parts = [];
        for (let node = element; node; node = node.parentElement) {
            const id = node.id ? '#' + CSS.escape(node.id) : '';
            if (id && unique(id)) {
                parts.unshift(id);
                break;
            }
            let part = CSS.escape(node.localName) + [...node.classList].slice(0, MAX_CLASSES).map((name) => '.' + CSS.escape(name)).join('');
            const twins = node.parentElement ? [...node.parentElement.children].filter((other) => other.localName === node.localName) : [];
            if (twins.length > 1 && !unique([part, ...parts].join(' > '))) {
                part += `:nth-of-type(${twins.indexOf(node) + 1})`;
            }
            parts.unshift(part);
            if (unique(parts.join(' > '))) {
                break;
            }
        }
        const own = parts.join(' > ');
        return scope.host ? selectorOf(scope.host) + ' >>> ' + own : own;
    };

    // 複製到沒有視窗的文件，元件的程式不會再執行一次；密碼與隱藏欄位的值不帶出去
    // Copied into a document without a window, so that no component runs again. The values of password and hidden fields stay here.
    const htmlOf = (element) => {
        const small = element.getElementsByTagName('*').length <= MAX_COPIED;
        const holder = document.implementation.createHTMLDocument('').createElement('div');
        holder.appendChild(holder.ownerDocument.importNode(element, small));
        for (const node of holder.querySelectorAll('*')) {
            if (['script', 'style', 'noscript'].includes(node.localName)) {
                node.textContent = '';
            }
            if (node.localName === 'input' && ['password', 'hidden'].includes(node.type)) {
                node.removeAttribute('value');
            }
            for (const attribute of [...node.attributes]) {
                if (attribute.value.length > MAX_ATTRIBUTE) {
                    attribute.value = cut(attribute.value, MAX_ATTRIBUTE);
                }
            }
        }
        return cut(holder.innerHTML, MAX_HTML);
    };

    const describe = (element) => {
        const box = element.getBoundingClientRect();
        const computed = getComputedStyle(element);
        return {
            url: location.href,
            title: document.title,
            selector: selectorOf(element),
            text: cut((element.innerText || '').trim(), MAX_TEXT),
            html: htmlOf(element),
            width: Math.round(box.width),
            height: Math.round(box.height),
            styles: STYLES.map((name) => `${name}: ${computed.getPropertyValue(name)}`).join('; '),
        };
    };

    const swallow = (event) => {
        event.preventDefault();
        event.stopImmediatePropagation();
    };
    const move = (event) => {
        hovered = elementAt(event);
        place();
    };
    const click = (event) => {
        swallow(event);
        // 網頁自己觸發的點擊不算 / A click made by the page itself does not count.
        const element = event.isTrusted ? elementAt(event) : null;
        if (element) {
            hovered = element;
            place();
            answer = JSON.stringify({element: describe(element)});
            release();
        }
    };
    const key = (event) => {
        if (event.key === 'Escape') {
            swallow(event);
            answer = JSON.stringify({cancelled: true});
            release();
        }
    };

    const listen = (method) => {
        SWALLOWED.forEach((name) => window[method](name, swallow, {capture: true, passive: false}));
        window[method]('mousemove', move, true);
        window[method]('click', click, true);
        window[method]('keydown', key, true);
    };
    const release = () => {
        if (picking) {
            picking = false;
            listen('removeEventListener');
        }
    };
    listen('addEventListener');
    window.addEventListener('scroll', place, true);
    window.addEventListener('resize', place);

    window.jePicker = {
        take: () => {
            const taken = answer;
            answer = '';
            return taken;
        },
        stop: () => {
            release();
            window.removeEventListener('scroll', place, true);
            window.removeEventListener('resize', place);
            frame.remove();
            delete window.jePicker;
        },
    };
})();
