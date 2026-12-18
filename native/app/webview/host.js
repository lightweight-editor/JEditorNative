// 在 JEditorWidgets 裡顯示一個 Jupyter 元件，並把它的每個模型經由編輯器接到真正的核心。
// Shows one Jupyter widget inside JEditorWidgets and connects each of its models to the real kernel through the editor.
(function () {
    "use strict";

    const handlers = {};
    let host = null;

    function toBase64(buffer) {
        const bytes = new Uint8Array(buffer.buffer || buffer, buffer.byteOffset || 0, buffer.byteLength);
        let text = "";
        for (let i = 0; i < bytes.length; i += 1) {
            text += String.fromCharCode(bytes[i]);
        }
        return btoa(text);
    }

    function fromBase64(text) {
        const binary = atob(text);
        const bytes = new Uint8Array(binary.length);
        for (let i = 0; i < binary.length; i += 1) {
            bytes[i] = binary.charCodeAt(i);
        }
        return new DataView(bytes.buffer);
    }

    // 模型送出的訊息交給編輯器轉給核心 / Messages a model sends go to the editor, which forwards them to the kernel.
    function makeComm(id) {
        return {
            comm_id: id,
            target_name: "jupyter.widget",
            open() { return ""; },
            send(data, callbacks, metadata, buffers) {
                host.send(JSON.stringify({ comm_id: id, data: data, buffers: (buffers || []).map(toBase64) }));
                return "";
            },
            close() { return ""; },
            on_msg(callback) { (handlers[id] = handlers[id] || []).push(callback); },
            on_close() {},
        };
    }

    // 核心的更新由編輯器送進來 / The kernel's updates arrive from the editor.
    window.jeditorReceive = function (packet) {
        const content = packet.content || {};
        const callbacks = handlers[content.comm_id];
        if (packet.kind !== "comm_msg" || !callbacks) {
            return;
        }
        const message = { content: { comm_id: content.comm_id, data: content.data }, buffers: (packet.buffers || []).map(fromBase64) };
        callbacks.forEach(function (callback) { callback(message); });
    };

    function fail(error) {
        document.getElementById("error").textContent = String(error);
        host.log(String((error && error.stack) || error));
    }

    function start(spec) {
        require(["@jupyter-widgets/html-manager"], function (lib) {
            const manager = new lib.HTMLManager({ loader: lib.requireLoader });
            window.jeditorManager = manager;
            manager.set_state(spec.state).then(function (models) {
                models.forEach(function (model) {
                    const comm = makeComm(model.model_id);
                    model.comm = comm;
                    model.comm_live = true;
                    comm.on_msg(model._handle_comm_msg.bind(model));
                });
                return manager.get_model(spec.view);
            }).then(function (model) {
                return manager.create_view(model);
            }).then(function (view) {
                return manager.display_view(view, document.getElementById("widget"));
            }).then(function () {
                host.ready();
            }).catch(fail);
        }, fail);
    }

    new QWebChannel(qt.webChannelTransport, function (channel) {
        host = channel.objects.host;
        host.spec(function (json) { start(JSON.parse(json)); });
    });
}());
