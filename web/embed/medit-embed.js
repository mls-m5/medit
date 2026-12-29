// medit on any page (docs/embed-design.md):
//
//   <script src=".../embed/medit-embed.js"></script>
//   const editor = await medit.create(element, {path: "a.cpp", text: "..."});
//   editor.text(); editor.text("new"); editor.onChange(f); editor.onSave(f);
//   editor.focus(); editor.destroy();
//   editor.setDiagnostics([{line, column, endLine, endColumn, severity, message}]);
//   editor.goto(line, column); editor.keymap("vim" | "human"); editor.keymap();
//   editor.cursor(); editor.command("format_document"); editor.screen();
//   editor.onOpen(({path, line, column}) => ...);
//   editor.onEscape(({reason, keymap}) => ...);
//   const server = await medit.languageServer({extensions: [".msp"],
//       languageId: "matsprak", send: (text) => worker.postMessage(text)});
//   server.receive(message);
//
// medit (medit-embed-core.js and .wasm) and its font are loaded from next to
// this script, once, on the first create.
(function () {
    'use strict';
    const script = document.currentScript;
    const base = new URL('.', script ? script.src : location.href).href;
    let loading = null;

    function addScript(src) {
        return new Promise(function (resolve, reject) {
            const tag = document.createElement('script');
            tag.src = src;
            tag.onload = resolve;
            tag.onerror = function () { reject(new Error('could not load ' + src)); };
            document.head.appendChild(tag);
        });
    }

    // The font the canvas renderer measures its cells from (JetBrains Mono,
    // SIL OFL 1.1: fonts/JetBrainsMono-OFL.txt)
    function loadFont() {
        if (!document.fonts || typeof FontFace === 'undefined') {
            return Promise.resolve();
        }
        const font = new FontFace('JetBrains Mono',
            'url(' + base + 'fonts/JetBrainsMono-Regular.woff2) format("woff2")');
        document.fonts.add(font);
        return font.load().catch(function () {});
    }

    function load() {
        if (!loading) {
            loading = Promise.all([loadFont(), addScript(base + 'medit-embed-core.js')])
                .then(function () {
                    return createMeditModule({
                        locateFile: function (file) { return base + file; },
                        print: function (text) { console.log(text); },
                        printErr: function (text) { console.error(text); },
                    });
                });
        }
        return loading;
    }

    // An editor filling `element`, with its options (see the design)
    async function create(element, options) {
        const module = await load();
        const canvas = document.createElement('canvas');
        canvas.tabIndex = -1;
        canvas.style.display = 'block';
        canvas.style.width = '100%';
        canvas.style.height = '100%';
        canvas.addEventListener('contextmenu', function (e) { e.preventDefault(); });
        element.appendChild(canvas);
        const id = module.create(canvas, options || {});
        let destroyed = false;
        return {
            text: function (text) {
                if (text === undefined) {
                    return module.text(id);
                }
                module.setText(id, String(text));
            },
            onChange: function (callback) { module.onChange(id, callback); },
            onSave: function (callback) { module.onSave(id, callback); },
            // Another file it would open (go to definition into another
            // file): callback({path, line, column}), for the page to show
            onOpen: function (callback) { module.onOpen(id, callback); },
            // To leave the editor: callback({reason, keymap}). reason is
            // "escape" (Escape with nothing to cancel, human keys only: in
            // vim's normal mode Escape is pressed all the time) or "quit"
            // (the quit command, or Ctrl+W with nothing else to close)
            onEscape: function (callback) { module.onEscape(id, callback); },
            // {line, column} from 1, as for goto
            cursor: function () { return module.cursorPosition(id); },
            // A command by name, as from the palette ("format_document")
            command: function (name) { return module.runCommand(id, String(name)); },
            // The rows as drawn, for tests
            screen: function () { return module.screenRows(id); },
            // Lines and columns from 1, as compilers print them; replaces the
            // diagnostics given before ([] clears them)
            setDiagnostics: function (list) { module.setDiagnostics(id, Array.from(list || [])); },
            goto: function (line, column) { module.gotoPosition(id, line | 0, (column || 1) | 0); },
            // keymap("vim" | "human") switches it; keymap() gives the one
            // now (the user may have switched it)
            keymap: function (name) {
                if (name === undefined) {
                    return module.keymapName(id);
                }
                module.setKeymap(id, String(name));
            },
            focus: function () {
                const input = document.getElementById(canvas.dataset.meditInput);
                if (input) {
                    input.focus();
                }
            },
            destroy: function () {
                if (!destroyed) {
                    destroyed = true;
                    module.destroy(id);
                    canvas.remove();
                }
            },
        };
    }

    // A language server the page runs (in a worker, say) for files with
    // these extensions; before the editors of such files are made. medit's
    // own client talks to it: options.send(text) gets each of medit's
    // messages (JSON text), and receive(message) takes the server's.
    async function languageServer(options) {
        const module = await load();
        const id = module.addLanguageServer({
            extensions: Array.from(options.extensions || []),
            name: String(options.name || 'language server'),
            languageId: String(options.languageId || 'plaintext'),
            send: function (text) { options.send(text); },
        });
        return {
            receive: function (message) {
                module.receiveFromServer(id, typeof message === 'string' ? message : JSON.stringify(message));
            },
        };
    }

    window.medit = {create: create, languageServer: languageServer};
})();
