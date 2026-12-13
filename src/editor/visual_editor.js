// Runs only in Qt WebEngine's ApplicationWorld, never in a book's JS world.
(() => {
    "use strict";
    const XHTML = "http://www.w3.org/1999/xhtml";
    const body = document.body;
    if (!body || !document.head || body.namespaceURI !== XHTML || document.documentElement.localName !== "html")
        return false;

    const serializer = new XMLSerializer();
    const originalEditable = body.getAttribute("contenteditable");
    const originalSpell = body.getAttribute("spellcheck");
    const originalStyle = document.createElementNS(XHTML, "style");
    const baseEditorStyle = `
        html { overflow-wrap: break-word; }
        body:focus { outline: none; }
        body[contenteditable="true"] td, body[contenteditable="true"] th {
            outline: 1px dashed #9998;
            min-width: 2em;
        }
        body[contenteditable="true"] th { background-color: #e0e7ef; }
        body[contenteditable="true"] img { max-width: 100%; }
    `;
    let darkPreview = false, selectionStyle = "";
    const previewFonts = `
        @font-face { font-family: "Google Sans"; src: url("bookforge://book/__bookforge_assets__/GoogleSans.ttf") format("truetype"); font-weight: 400 700; font-style: normal; font-display: swap; }
        @font-face { font-family: "Google Sans"; src: url("bookforge://book/__bookforge_assets__/GoogleSans-Italic.ttf") format("truetype"); font-weight: 400 700; font-style: italic; font-display: swap; }
    `;
    function updateEditorStyle() {
        originalStyle.textContent = baseEditorStyle + previewFonts + (darkPreview ? `
            html { background: #20242c !important; color-scheme: dark; }
            body { background-color: #20242c !important; color: #e5e7eb !important; }
            body a { color: #94bfff !important; }
            body .bf-navigation a { color: #123d66 !important; }
            body[contenteditable="true"] th { background-color: #384452; }
            body hr { border-color: #727e90 !important; }
        ` : "") + selectionStyle;
    }
    updateEditorStyle();
    document.head.appendChild(originalStyle);
    body.contentEditable = "true";
    body.setAttribute("spellcheck", "false");
    document.execCommand("defaultParagraphSeparator", false, "p");

    const $ = (name) => document.createElementNS(XHTML, name);
    function cursorRange() {
        const sel = window.getSelection();
        if (!sel || !sel.rangeCount) return null;
        const range = sel.getRangeAt(0);
        return body.contains(range.commonAncestorContainer) ? range : null;
    }
    let savedRange = null;
    function rememberSelection() {
        const r = cursorRange();
        if (r) savedRange = r.cloneRange();
    }
    document.addEventListener("selectionchange", rememberSelection);
    function restoreSelection() {
        const range = savedRange && body.contains(savedRange.commonAncestorContainer)
            ? savedRange : null;
        body.focus({ preventScroll: true });
        if (range) {
            const sel = window.getSelection();
            sel.removeAllRanges();
            sel.addRange(range);
        } else if (!cursorRange()) {
            const next = document.createRange();
            next.selectNodeContents(body);
            next.collapse(true);
            window.getSelection().removeAllRanges();
            window.getSelection().addRange(next);
        }
    }
    function placeCaret(node) {
        const range = document.createRange();
        range.selectNodeContents(node);
        range.collapse(true);
        const sel = window.getSelection();
        sel.removeAllRanges();
        sel.addRange(range);
        savedRange = range.cloneRange();
    }
    function nodePath(node) {
        const path = [];
        while (node !== body && node && node.parentNode) {
            path.unshift(Array.prototype.indexOf.call(node.parentNode.childNodes, node));
            node = node.parentNode;
        }
        return node === body ? path : null;
    }
    function bookmark() {
        const r = cursorRange() || savedRange;
        if (!r) return null;
        return [nodePath(r.startContainer), r.startOffset, nodePath(r.endContainer), r.endOffset];
    }
    function restoreBookmark(mark) {
        if (!mark || !mark[0] || !mark[2]) { placeCaret(body); return false; }
        const find = path => path.reduce((n, i) => n && n.childNodes[i], body);
        const a = find(mark[0]), b = find(mark[2]);
        if (!a || !b) { placeCaret(body); return false; }
        const bound = n => n.nodeType === Node.TEXT_NODE ? n.length : n.childNodes.length;
        const range = document.createRange();
        range.setStart(a, Math.min(mark[1], bound(a)));
        range.setEnd(b, Math.min(mark[3], bound(b)));
        window.getSelection().removeAllRanges();
        window.getSelection().addRange(range);
        savedRange = range.cloneRange();
        return true;
    }
    // A history state includes the caret and the viewport. Capture these together
    // immediately before every edit (not just when a body snapshot is created).
    function caretRect() {
        const r = cursorRange() || savedRange;
        if (!r || !body.contains(r.commonAncestorContainer)) return null;
        const point = r.cloneRange();
        point.collapse(true);
        const rect = point.getBoundingClientRect();
        return rect.height > 0 ? rect : null;
    }
    function rememberViewport(entry) {
        entry.mark = bookmark();
        entry.x = window.scrollX;
        entry.y = window.scrollY;
        const rect = caretRect();
        entry.caretY = rect && rect.top >= 0 && rect.top < window.innerHeight ? rect.top : null;
    }
    function snapshot() {
        const entry = {xml:serializer.serializeToString(body)};
        rememberViewport(entry);
        return entry;
    }
    function sameBookmark(a,b) {
        return JSON.stringify(a) === JSON.stringify(b);
    }
    let restoreGeneration=0, lastInputMark=null;
    function cancelViewportRestore() { ++restoreGeneration; }
    // A delayed layout/focus adjustment must not override the next user gesture.
    for(const event of ["pointerdown","keydown","wheel","touchstart","beforeinput"])
        document.addEventListener(event,cancelViewportRestore,{capture:true,passive:true});
    // Unified undo for native typing and DOM-based table editing. Bound memory and coalesce typing.
    let history = [snapshot()], index = 0, lastType = 0, timer = 0, revision = 0;
    let baseline = history[0].xml;
    function checkpoint(typing = false) {
        clearTimeout(timer);
        timer = 0;
        const next = snapshot();
        if (next.xml === history[index].xml) {
            rememberViewport(history[index]);
            return;
        }
        if (typing && lastType && Date.now() - lastType < 750 && index === history.length - 1 && index > 0) {
            history[index] = next;
        } else {
            history.splice(index + 1);
            history.push(next);
            index += 1;
        }
        ++revision;
        lastType = typing ? Date.now() : 0;
        let total = history.reduce((sum, h) => sum + h.xml.length * 2, 0);
        while (history.length > 2 && (history.length > 50 || total > 48 * 1024 * 1024)) {
            total -= history.shift().xml.length * 2;
            --index;
        }
    }
    function flush() { checkpoint(false); lastType = 0; lastInputMark=null; }
    function applyHistory(entry) {
        const parsed = new DOMParser().parseFromString(entry.xml, "application/xml");
        const other = parsed.documentElement;
        if (other.localName !== "body" || other.namespaceURI !== XHTML)
            throw new Error("Не удалось восстановить это изменение.");
        for (const attr of Array.from(body.attributes))
            body.removeAttributeNS(attr.namespaceURI, attr.localName);
        for (const attr of Array.from(other.attributes))
            body.setAttributeNS(attr.namespaceURI, attr.name, attr.value);
        body.replaceChildren(...Array.from(other.childNodes, n => document.importNode(n, true)));
        savedRange = null;
        body.focus({ preventScroll: true });
        const restored=restoreBookmark(entry.mark);
        const generation=++restoreGeneration;
        const {x,y:storedY,caretY}=entry;
        function restoreViewport() {
            if(generation!==restoreGeneration)return;
            // Keep the restored caret at the same vertical screen position when
            // document layout has changed, otherwise restore the saved offset.
            const rect=restored&&caretY!==null?caretRect():null;
            const y=rect?window.scrollY+rect.top-caretY:storedY;
            window.scrollTo({left:x,top:y,behavior:"instant"});
        }
        restoreViewport();
        // Chromium can adjust the viewport once more after replacing the body or
        // after the Qt view regains focus. Correct that after layout as well.
        requestAnimationFrame(()=>{restoreViewport();requestAnimationFrame(restoreViewport);});
    }
    function undo(delta) {
        flush();
        const next = index + delta;
        if (next >= 0 && next < history.length) {
            index = next;
            ++revision;
            clearCellSelection();
            selectedRule = null; selectedImage=null;
            applyHistory(history[index]);
        }
    }
    function prepareNativeMutation() {
        // A click or cursor move between quick edits starts a new undo group.
        const mark=bookmark();
        if(timer && lastInputMark && !sameBookmark(mark,lastInputMark))flush();
        if(!timer){
            if(lastType && !sameBookmark(mark,history[index].mark))lastType=0;
            rememberViewport(history[index]);
        }
    }
    let composing = false;
    body.addEventListener("beforeinput", e => {
        if (e.inputType === "historyUndo" || e.inputType === "historyRedo") {
            e.preventDefault();
            if(!composing)undo(e.inputType === "historyUndo" ? -1 : 1);
        } else if(!composing){
            prepareNativeMutation();
            if((e.inputType==="deleteContentBackward"||e.inputType==="deleteContentForward")&&joinAtCaret(e.inputType==="deleteContentBackward"))e.preventDefault();
        }
    });
    body.addEventListener("compositionstart", () => { flush(); composing = true; });
    body.addEventListener("compositionend", () => { composing = false; checkpoint(true); });
    body.addEventListener("input", () => {
        if (!composing) {
            lastInputMark=bookmark();
            clearTimeout(timer);
            timer = setTimeout(() => checkpoint(true), 200);
        }
    });
    document.addEventListener("keydown", e => {
        if (!(e.ctrlKey || e.metaKey) || e.altKey) return;
        const k = e.key.toLowerCase();
        if (k === "z" || k === "y") {
            e.preventDefault();
            if(!composing)undo(k === "y" || e.shiftKey ? 1 : -1);
        }
    });
    // Links are resolved here, but native code decides whether an EPUB target is safe
    // and loads it only after capturing current edits. No external navigation.
    let pendingLink = "", selectedRule = null, selectedImage = null, suppressLinkClick = false;
    document.addEventListener("click", e => {
        const element = e.target.closest && e.target.closest("img, a[href], area[href], hr, button, input, select, textarea");
        if (!element || element.localName !== "img") selectedImage=null;
        if (!element) return;
        e.preventDefault();
        if(element.localName==="img") {
            clearCellSelection();selectedRule=null;selectedImage=element;
            const r=document.createRange();r.selectNode(element);
            const sel=window.getSelection();sel.removeAllRanges();sel.addRange(r);savedRange=r.cloneRange();return;
        }
        if (element.localName === "hr") {
            clearCellSelection();
            selectedRule = element;
            const range = document.createRange();
            range.selectNode(element);
            window.getSelection().removeAllRanges();
            window.getSelection().addRange(range);
            savedRange = range.cloneRange();
            return;
        }
        if ((element.localName === "a" || element.localName === "area") &&
            !suppressLinkClick && !cellSelection && window.getSelection().isCollapsed)
            pendingLink = element.getAttribute("href") || "";
        suppressLinkClick = false;
    }, true);
    function jumpTo(fragment) {
        cancelViewportRestore();
        clearCellSelection(); selectedRule=null; selectedImage=null;
        if (!fragment) { window.scrollTo(0, 0); return true; }
        const el = document.getElementById(fragment) ||
            Array.from(document.getElementsByTagNameNS(XHTML, "a")).find(a => a.getAttribute("name") === fragment);
        if (!el) return false;
        el.scrollIntoView({block:"center", behavior:"instant"});
        if (body.contains(el)) placeCaret(el);
        return true;
    }
    document.addEventListener("submit", e => e.preventDefault(), true);
    body.addEventListener("paste", e => {
        e.preventDefault();
        const text=e.clipboardData.getData("text/plain");
        if(!cellSelection){cancelViewportRestore();flush();document.execCommand("insertText",false,text);flush();return;}
        const {table,top,bottom,left,right,cells,start}=cellSelection;
        const rows=text.replace(/\r\n/g,"\n").split("\n").map(r=>r.split("\t"));
        const scalar=rows.length===1&&rows[0].length===1;
        if(!scalar && (rows.length!==bottom-top+1||rows.some(r=>r.length!==right-left+1)||
            cells.size!==(bottom-top+1)*(right-left+1)))return; // avoid spilling into unselected cells
        flush();
        const m=gridFor(table);
        if(scalar)for(const c of cells)c.textContent=text;
        else for(let y=top;y<=bottom;y++)for(let x=left;x<=right;x++)m.grid[y][x].textContent=rows[y-top][x-left];
        placeCaret(start);flush();
    });
    body.addEventListener("drop", e => e.preventDefault());

    function elementAtCaret() {
        const range = cursorRange() || savedRange;
        const node = range && range.startContainer;
        return node && (node.nodeType === Node.ELEMENT_NODE ? node : node.parentElement);
    }
    function cellAtCaret() {
        const node = elementAtCaret();
        return node && node.closest("td,th");
    }
    function blankCell(tag = "td") {
        const cell = $(tag);
        cell.appendChild($("br"));
        return cell;
    }
    function insertTable({ rows, cols, header }) {
        if (!Number.isInteger(rows) || !Number.isInteger(cols) ||
            rows < 1 || rows > 100 || cols < 1 || cols > 30)
            throw new Error("Выберите от 1 до 100 строк и от 1 до 30 столбцов.");
        if (cellAtCaret()) throw new Error("Установите курсор вне существующей таблицы.");
        const table = $("table");
        table.style.borderCollapse = "collapse";
        table.style.width = "100%";
        for (let r = 0; r < rows; ++r) {
            const sectionName = header && r === 0 ? "thead" : "tbody";
            let section = Array.from(table.children).find(n => n.localName === sectionName);
            if (!section) { section = $(sectionName); table.appendChild(section); }
            const row = $("tr");
            for (let c = 0; c < cols; ++c) {
                const cell = blankCell(header && r === 0 ? "th" : "td");
                cell.style.border = "1px solid #777";
                cell.style.padding = "0.3em";
                if (header && r === 0) cell.setAttribute("scope", "col");
                row.appendChild(cell);
            }
            section.appendChild(row);
        }
        // Native insertion splits the surrounding paragraph correctly. An empty paragraph
        // after the table always provides a place to continue writing.
        if (!document.execCommand("insertHTML", false, serializer.serializeToString(table) + "<p><br/></p>"))
            throw new Error("Нельзя вставить таблицу в этом месте.");
    }

    // Coordinates in the visual grid, including colspan/rowspan. Reject malformed
    // or unsupported tables rather than damaging their cells.
    function gridFor(table) {
        const rows = Array.from(table.rows);
        if (!rows.length || rows.length > 1000) throw new Error("Размер таблицы не поддерживается.");
        const grid = rows.map(() => []);
        const positions = new Map();
        for (let r = 0; r < rows.length; ++r) {
            let c = 0;
            for (const cell of Array.from(rows[r].cells)) {
                while (grid[r][c]) ++c;
                const w = cell.colSpan, h = cell.rowSpan;
                if (!h || h > rows.length - r || w > 100 || c + w > 100 ||
                    rows[r + h - 1].parentNode !== rows[r].parentNode)
                    throw new Error("Структура объединённых ячеек не поддерживается.");
                positions.set(cell, { r, c, w, h });
                for (let y = r; y < r + h; ++y) for (let x = c; x < c + w; ++x) {
                    if (grid[y][x]) throw new Error("Ячейки таблицы перекрываются.");
                    grid[y][x] = cell;
                }
                c += w;
            }
        }
        const width = Math.max(...grid.map(r => r.length));
        if (!width || grid.some(r => r.length !== width ||
            Array.from({ length: width }, (_, i) => !r[i]).some(Boolean)))
            throw new Error("Таблица не образует прямоугольную сетку.");
        return { rows, grid, width, positions };
    }
    // Cell selections are a separate logical rectangle, never a native text Range
    // spanning intervening rows. The visual highlight lives only in the editor stylesheet.
    let cellSelection = null, dragCell = null, pendingCopy = null, pointerSelecting=false, dragX=0, dragY=0;
    function selectorFor(node) {
        const parts = [];
        for (let n = node; n && n !== body; n = n.parentElement)
            parts.unshift(n.localName + ":nth-child(" + (Array.from(n.parentElement.children).indexOf(n)+1) + ")");
        return "body > " + parts.join(" > ");
    }
    function clearCellSelection() {
        if (!cellSelection && !selectionStyle) return;
        cellSelection = null;
        selectionStyle = "";
        updateEditorStyle();
    }
    function selectCells(start, end) {
        const table = start.closest("table");
        if (!table || table !== end.closest("table")) return false;
        const m = gridFor(table), a = m.positions.get(start), b = m.positions.get(end);
        if (!a || !b) return false;
        let top = Math.min(a.r,b.r), bottom = Math.max(a.r+a.h-1,b.r+b.h-1);
        let left = Math.min(a.c,b.c), right = Math.max(a.c+a.w-1,b.c+b.w-1);
        // Expand across intersecting merged cells, so no half-cell is selected.
        let grew = true;
        while (grew) {
            grew = false;
            for (let y=top;y<=bottom;y++) for(let x=left;x<=right;x++) {
                const p=m.positions.get(m.grid[y][x]);
                const bounds=[Math.min(top,p.r), Math.max(bottom,p.r+p.h-1),
                    Math.min(left,p.c), Math.max(right,p.c+p.w-1)];
                if (bounds[0]!==top || bounds[1]!==bottom || bounds[2]!==left || bounds[3]!==right) {
                    [top,bottom,left,right]=bounds; grew=true;
                }
            }
        }
        if ((bottom-top+1)*(right-left+1)>5000) return false;
        const cells = new Set();
        for(let y=top;y<=bottom;y++) for(let x=left;x<=right;x++) cells.add(m.grid[y][x]);
        cellSelection = {table, cells, start, top, bottom, left, right};
        selectionStyle = "\n" + Array.from(cells,selectorFor).join(",\n") +
            " { outline: 2px solid #4c9aff !important; outline-offset: -2px !important; background-color: rgba(76,154,255,.22) !important; }";
        updateEditorStyle();
        placeCaret(start);
        return true;
    }
    document.addEventListener("mousedown", e => {
        if (e.button !== 0) return;
        selectedRule = null; suppressLinkClick = false; pointerSelecting=true; dragX=e.clientX;dragY=e.clientY;
        const cell = e.target.closest && e.target.closest("td,th");
        if (e.shiftKey && cellSelection && cell && cell.closest("table") === cellSelection.table) {
            try { if(selectCells(cellSelection.start,cell)) { e.preventDefault(); return; } } catch (_) {}
        }
        clearCellSelection();
        if(e.ctrlKey && cell) {
            try { if(selectCells(cell,cell)) {e.preventDefault();suppressLinkClick=true;return;} } catch (_) {}
        }
        dragCell = cell || null;
    }, true);
    document.addEventListener("mousemove", e => {
        if (!dragCell || !(e.buttons & 1)) return;
        const cell = e.target.closest && e.target.closest("td,th");
        if (!cell || cell.closest("table") !== dragCell.closest("table")) return;
        if (cell !== dragCell || cellSelection) {
            if(e.isTrusted&&!cellSelection&&Math.hypot(e.clientX-dragX,e.clientY-dragY)<5)return;
            try {
                if (selectCells(dragCell,cell)) { suppressLinkClick=true; e.preventDefault(); }
            } catch (_) { /* malformed table: keep normal text selection */ }
        }
    }, true);
    document.addEventListener("mouseup", e => {
        if (cellSelection && dragCell) {
            e.preventDefault();
            placeCaret(cellSelection.start);
        }
        dragCell = null;pointerSelecting=false;
    }, true);
    function selectedText() {
        const {table,top,bottom,left,right}=cellSelection, m=gridFor(table), seen=new Set();
        const lines=[];
        for(let y=top;y<=bottom;y++) {
            const row=[];
            for(let x=left;x<=right;x++) {
                const c=m.grid[y][x];
                row.push(seen.has(c)?"":c.innerText.replace(/[\t\r\n]+/g," "));
                seen.add(c);
            }
            lines.push(row.join("\t"));
        }
        return lines.join("\n");
    }
    body.addEventListener("copy", e => {
        if (!cellSelection) return;
        e.clipboardData.setData("text/plain",selectedText()); e.preventDefault();
    });
    body.addEventListener("keydown", e => {
        if (!cellSelection) return;
        if(e.key==="Escape") { clearCellSelection(); return; }
        if((e.ctrlKey||e.metaKey) && !e.altKey && e.key.toLowerCase()==="c") {
            e.preventDefault(); pendingCopy=selectedText(); return;
        }
        if(e.key==="Delete" || e.key==="Backspace") {
            e.preventDefault(); flush();
            for(const cell of cellSelection.cells) cell.replaceChildren($("br"));
            placeCaret(cellSelection.start); flush(); return;
        }
        if(!e.ctrlKey && !e.metaKey && !e.altKey && e.key.length===1) clearCellSelection();
    }, true);
    function convertCell(cell,tag) {
        if(cell.localName===tag)return cell;
        const next=$(tag);for(const a of Array.from(cell.attributes))next.setAttributeNS(a.namespaceURI,a.name,a.value);
        if(tag==="td")next.removeAttribute("scope");
        else if(!next.hasAttribute("scope")&&cell.parentElement.rowIndex===0)next.setAttribute("scope","col");
        next.append(...Array.from(cell.childNodes));cell.replaceWith(next);return next;
    }
    const cellAlignment={"table:alignTop":["verticalAlign","top"],"table:alignMiddle":["verticalAlign","middle"],"table:alignBottom":["verticalAlign","bottom"],"table:alignLeft":["textAlign","left"],"table:alignCenter":["textAlign","center"],"table:alignRight":["textAlign","right"]};
    function alignCell(cell,setting){
        const [property,value]=setting,css=property==="textAlign"?"text-align":"vertical-align";
        // Explicit cell formatting must win over book CSS with !important.
        cell.style.setProperty(css,value,"important");
        if(property==="textAlign")for(const b of cell.querySelectorAll("p,h1,h2,h3,h4,h5,h6,div,li,blockquote,span,a"))if(b.closest("td,th")===cell){
            if(["span","a"].includes(b.localName)&&!b.style.getPropertyValue(css))continue;
            b.style.setProperty(css,value,"important");
        }
    }
    const markerStyles={disc:"disc",circle:"circle",square:"square",triangle:'"▸ "',diamond:'"◆ "',arrow:'"➜ "',dash:'"– "',check:'"✓ "'};
    function listInCell(cell,ordered,marker){
        if(marker!==null&&!(marker in markerStyles))throw new Error("Неизвестный маркер.");
        const list=$(ordered?"ol":"ul");if(marker!==null)list.style.listStyleType=markerStyles[marker];
        let inline=null;
        const blocks=new Set(["p","h1","h2","h3","h4","h5","h6","div","blockquote","pre","figure","table","section"]);
        function finish(){if(!inline)return;if(inline.textContent.trim()||inline.querySelector("img,svg,br,[id]")){removeListPrefix(inline);list.appendChild(inline);}inline=null;}
        for(const node of Array.from(cell.childNodes)){
            if(node.nodeType===Node.ELEMENT_NODE&&["ol","ul"].includes(node.localName)){
                finish();if(node.id){const anchor=$("span");anchor.id=node.id;const first=node.querySelector("li");if(first)first.prepend(anchor);}
                for(const li of Array.from(node.children)){if(li.localName!=="li")continue;li.removeAttribute("value");removeListPrefix(li);list.appendChild(li);}
                node.remove();
            }else if(node.nodeType===Node.ELEMENT_NODE&&blocks.has(node.localName)){
                finish();const li=$("li");removeListPrefix(node);li.appendChild(node);list.appendChild(li);
            }else if(node.nodeType===Node.ELEMENT_NODE&&node.localName==="br"){
                finish();node.remove();
            }else{
                if(!inline)inline=$("li");inline.appendChild(node);
            }
        }
        finish();for(const li of list.children)listTypography(li);if(!list.children.length){const li=$("li");li.appendChild($("br"));list.appendChild(li);}
        cell.replaceChildren(list);
    }
    function selectedCellsCommand(name,value) {
        const selected=cellSelection;
        const cellStyles={"table:cellColor":"backgroundColor","table:cellAlign":"verticalAlign",
            "table:cellPadding":"padding","table:cellBorder":"borderWidth"};
        if(name==="paragraphize"){
            for(const cell of selected.cells){
                const r=document.createRange();r.selectNodeContents(cell);selectRange(r);paragraphsFromSelection(r,cell);
            }
            placeCaret(selected.start);return true;
        }
        if(["insertOrderedList","insertUnorderedList","listMarker"].includes(name)){
            for(const cell of selected.cells)listInCell(cell,name==="insertOrderedList",name==="listMarker"?String(value):null);
            placeCaret(selected.start);return true;
        }
        if(["table:header","table:makeHeader","table:makeData"].includes(name)){
            const tag=name==="table:makeData"?"td":name==="table:makeHeader"||Array.from(selected.cells).some(c=>c.localName==="td")?"th":"td";
            const {table,top,bottom,left,right}=selected;
            for(const cell of selected.cells)convertCell(cell,tag);
            const model=gridFor(table);selectCells(model.grid[top][left],model.grid[bottom][right]);return true;
        }
        if(cellAlignment[name]){for(const c of selected.cells)alignCell(c,cellAlignment[name]);}
        else if(/^justify(Left|Center|Right|Full)$/.test(name)){for(const c of selected.cells)alignCell(c,["textAlign",{justifyLeft:"left",justifyCenter:"center",justifyRight:"right",justifyFull:"justify"}[name]]);}
        else if(name==="fontSizeCss"){for(const c of selected.cells)c.style.fontSize=String(value);}
        else if(cellStyles[name]) {
            for(const c of selected.cells) {
                if(name==="table:cellAlign")alignCell(c,["verticalAlign",value]);else c.style[cellStyles[name]]=(name==="table:cellPadding"||name==="table:cellBorder")?value+"px":value;
                if(name==="table:cellBorder") c.style.borderStyle=value?"solid":"none";
            }
        } else if (["bold","italic","underline","strikeThrough","subscript","superscript","justifyLeft","justifyCenter","justifyRight","justifyFull","fontName","fontSize","foreColor","hiliteColor","removeFormat"].includes(name)) {
            let targetState = null;
            const toggle = ["bold","italic","underline","strikeThrough","subscript","superscript"].includes(name);
            for(const c of selected.cells) {
                const r=document.createRange(); r.selectNodeContents(c);
                const sel=window.getSelection(); sel.removeAllRanges(); sel.addRange(r);
                if(toggle) {
                    if(targetState===null) targetState=!document.queryCommandState(name);
                    if(document.queryCommandState(name)===targetState) continue;
                }
                document.execCommand("styleWithCSS",false,["foreColor","hiliteColor","fontName","fontSize"].includes(name));
                document.execCommand(name,false,value??null);
            }
        } else return false;
        placeCaret(selected.start);
        return true;
    }
    function ruleAtCaret() {
        if (selectedRule && body.contains(selectedRule)) return selectedRule;
        const r=cursorRange() || savedRange;
        if(!r) return null;
        const n=r.startContainer;
        if(n.nodeType===Node.ELEMENT_NODE) {
            if(n.localName==="hr") return n;
            const hit=n.childNodes[r.startOffset];
            if(hit && hit.localName==="hr") return hit;
            const prev=n.childNodes[r.startOffset-1];
            if(r.collapsed && prev && prev.localName==="hr") return prev;
        }
        return null;
    }
    function addAt(model, row, column, cell) {
        const before = Array.from(row.cells).find(n => model.positions.has(n) && model.positions.get(n).c >= column);
        row.insertBefore(cell, before || null);
    }
    function copyCellShape(cell) {
        const copy = blankCell(cell.localName);
        for (const attr of ["class", "style", "scope", "align", "valign"])
            if (cell.hasAttribute(attr)) copy.setAttribute(attr, cell.getAttribute(attr));
        return copy;
    }
    function joinTables(table,previous){
        function emptyGap(e){return e.localName==="p"&&!e.textContent.trim()&&!e.querySelector("img,svg,table,hr,a,[id]")&&!e.id;}
        const gaps=[];let other=previous?table.previousElementSibling:table.nextElementSibling;
        while(other&&emptyGap(other)){gaps.push(other);other=previous?other.previousElementSibling:other.nextElementSibling;}
        if(!other||other.localName!=="table"||other.parentElement!==table.parentElement)throw new Error("Рядом нет таблицы на том же уровне. Текст между таблицами не удаляется.");
        const first=previous?other:table,second=previous?table:other;
        const a=gridFor(first),b=gridFor(second);
        if(a.width!==b.width)throw new Error("Перед объединением сделайте одинаковое число логических столбцов в обеих таблицах.");
        if(second.caption&&(second.caption.textContent.trim()||second.caption.children.length))throw new Error("У второй таблицы есть подпись. Перенесите её в текст перед объединением.");
        const firstCell=second.rows[0].cells[0];
        if(second.id){const anchor=$("span");anchor.id=second.id;firstCell.insertBefore(anchor,firstCell.firstChild);}
        function asBody(section){
            if(section.localName==="tbody")return section;
            const bodyGroup=$("tbody");for(const at of Array.from(section.attributes))bodyGroup.setAttributeNS(at.namespaceURI,at.name,at.value);
            while(section.firstChild)bodyGroup.appendChild(section.firstChild);section.replaceWith(bodyGroup);return bodyGroup;
        }
        // Preserve all cells, spans, nested markup and anchors. The first table
        // defines the column geometry. A repeated header stays TH in a body group.
        if(first.tFoot)asBody(first.tFoot);
        let directGroup=null;
        for(const node of Array.from(second.children)){
            if(["thead","tbody","tfoot"].includes(node.localName)){first.appendChild(asBody(node));directGroup=null;}
            else if(node.localName==="tr"){if(!directGroup){directGroup=$("tbody");first.appendChild(directGroup);}directGroup.appendChild(node);}
        }
        for(const gap of gaps)gap.remove();second.remove();clearCellSelection();placeCaret(firstCell);
    }
    function tableEdit(action, value) {
        if (action === "insert") { insertTable(value); return; }
        const cell = cellAtCaret();
        if (!cell) throw new Error("Установите курсор в ячейку таблицы.");
        const table = cell.closest("table");
        if(cellAlignment["table:"+action]){alignCell(cell,cellAlignment["table:"+action]);return;}
        if(action==="joinNext"||action==="joinPrevious"){joinTables(table,action==="joinPrevious");return;}
        if (action === "delete") {
            const p = $("p"); p.appendChild($("br"));
            table.replaceWith(p); placeCaret(p); return;
        }
        if (action === "cellColor") { cell.style.backgroundColor = value; return; }
        if (action === "cellAlign") { alignCell(cell,["verticalAlign",value]); return; }
        if (action === "cellPadding") { cell.style.padding = value + "px"; return; }
        if (action === "cellBorder") { cell.style.borderWidth = value + "px"; cell.style.borderStyle = value ? "solid" : "none"; return; }
        if (action === "tableWidth") {
            const width=typeof value==="number"?value+"%":String(value);
            if(width!=="auto"&&!/^[0-9]+(?:\.[0-9]+)?(?:%|px|em)$/.test(width))throw new Error("Недопустимая ширина таблицы.");
            table.removeAttribute("width");table.style.width=width;return;
        }
        if (["header","makeHeader","makeData"].includes(action)) {
            const tag=action==="makeHeader"?"th":action==="makeData"?"td":cell.localName==="td"?"th":"td";
            placeCaret(convertCell(cell,tag));return;
        }
        if (action.startsWith("col") && Array.from(table.children).some(n => n.localName === "colgroup" || n.localName === "col"))
            throw new Error("Операции со столбцами недоступны для таблиц с явными группами столбцов.");
        const m = gridFor(table);
        const pos = m.positions.get(cell);
        if (!pos) throw new Error("Не удалось найти ячейку.");
        const {r, c, w, h} = pos;
        if (action === "split") {
            if (h === 1 && w === 1) throw new Error("Эта ячейка не объединена.");
            cell.removeAttribute("rowspan"); cell.removeAttribute("colspan");
            for (let y = r; y < r + h; ++y) {
                const before = Array.from(m.rows[y].cells).find(n => m.positions.has(n) && m.positions.get(n).c >= c + w);
                for (let x = c; x < c + w; ++x) {
                    if (y === r && x === c) continue;
                    m.rows[y].insertBefore(copyCellShape(cell), before || null);
                }
            }
            placeCaret(cell); return;
        }
        if (action === "mergeRight" || action === "mergeDown") {
            const other = action === "mergeRight" ? m.grid[r][c + w] : m.grid[r + h]?.[c];
            const p = m.positions.get(other);
            if (!p || other === cell ||
                (action === "mergeRight" ? p.r !== r || p.h !== h || p.c !== c + w :
                    p.c !== c || p.w !== w || p.r !== r + h ||
                    m.rows[p.r].parentNode !== m.rows[r].parentNode))
                throw new Error("Смежные ячейки не образуют прямоугольник.");
            // Preserve content (including anchors). The first cell's formatting wins.
            if (other.id) { const anchor = $("span"); anchor.id = other.id; cell.appendChild(anchor); }
            if (cell.textContent.trim() && other.textContent.trim()) cell.appendChild($("br"));
            cell.append(...Array.from(other.childNodes));
            if (action === "mergeRight") cell.colSpan = w + p.w;
            else cell.rowSpan = h + p.h;
            other.remove();
            placeCaret(cell); return;
        }
        if (action === "rowBefore" || action === "rowAfter") {
            const at = action === "rowBefore" ? r : r + h;
            const ref = action === "rowBefore" ? m.rows[r] : m.rows[r + h - 1];
            const tr = $("tr");
            const extended = new Set();
            for (let x = 0; x < m.width; ++x) {
                const above = at > 0 ? m.grid[at - 1][x] : null;
                const p = m.positions.get(above);
                if (p && p.r + p.h > at) {
                    if (!extended.has(above)) { above.rowSpan++; extended.add(above); }
                } else tr.appendChild(copyCellShape(m.grid[action === "rowBefore" ? r : r + h - 1][x]));
            }
            ref.parentNode.insertBefore(tr, action === "rowBefore" ? ref : ref.nextSibling);
            return;
        }
        if (action === "colBefore" || action === "colAfter") {
            const at = action === "colBefore" ? c : c + w;
            const extended = new Set();
            for (let y = 0; y < m.rows.length; ++y) {
                const prev = at > 0 ? m.grid[y][at - 1] : null;
                const p = m.positions.get(prev);
                if (p && p.c + p.w > at) {
                    if (!extended.has(prev)) { prev.colSpan++; extended.add(prev); }
                } else {
                    const adjacent = m.grid[y][Math.min(at, m.width - 1)];
                    addAt(m, m.rows[y], at, copyCellShape(adjacent));
                }
            }
            return;
        }
        if (action === "rowDelete") {
            if (m.rows.length === 1) throw new Error("Для удаления последней строки удалите таблицу.");
            for (const [n, p] of m.positions) {
                if (p.r < r && p.r + p.h > r) n.rowSpan--;
                else if (p.r === r && p.h > 1) {
                    n.rowSpan--;
                    addAt(m, m.rows[r + 1], p.c, n);
                }
            }
            const target = m.rows[r + 1] || m.rows[r - 1];
            m.rows[r].remove();
            placeCaret(target.cells[0] || target);
            return;
        }
        if (action === "colDelete") {
            if (m.width === 1) throw new Error("Для удаления последнего столбца удалите таблицу.");
            const affected = new Set(m.grid.map(row => row[c]));
            for (const n of affected) {
                if (m.positions.get(n).w > 1) n.colSpan--;
                else n.remove();
            }
            placeCaret(m.rows[r].cells[0] || m.rows[r]);
            return;
        }
        throw new Error("Неизвестная команда таблицы.");
    }

    function paragraphStyle(name, value) {
        const range = cursorRange();
        if (!range) throw new Error("Установите курсор в абзац.");
        const start = elementAtCaret();
        const block = start && start.closest("p,h1,h2,h3,h4,h5,h6,blockquote,pre,li");
        if (!block || !body.contains(block)) throw new Error("Установите курсор в абзац или заголовок.");
        if (name === "paragraphReset") {
            for (const property of ["line-height", "text-indent", "margin-top", "margin-bottom", "background-color"])
                block.style.removeProperty(property);
            if (!block.getAttribute("style")) block.removeAttribute("style");
        } else if (name === "paragraphClass") {
            if (value) block.setAttribute("class", value);
            else block.removeAttribute("class");
        } else {
            const property = {
                paragraphLineHeight:"lineHeight", paragraphIndent:"textIndent",
                paragraphSpaceBefore:"marginTop", paragraphSpaceAfter:"marginBottom",
                paragraphBackground:"backgroundColor"
            }[name];
            if (!property) throw new Error("Неизвестное свойство абзаца.");
            block.style[property] = value;
        }
    }

    const blockTags="p,h1,h2,h3,h4,h5,h6,pre,li,blockquote,figcaption,caption";
    function selectedBlocks() {
        const r=cursorRange()||savedRange;if(!r)return [];
        if(r.collapsed){
            let e=elementAtCaret(),b=e&&e.closest(blockTags);
            if(!b&&e&&e!==body&&e.localName==="div"&&!e.querySelector(blockTags))b=e;
            if(!b)return [];
            // A malformed nested heading is one paragraph, not two headings.
            let outer=b;for(let n=b.parentElement;n&&n!==body;n=n.parentElement)if(/^(p|h[1-6])$/.test(n.localName))outer=n;
            return [outer];
        }
        const candidates=Array.from(body.querySelectorAll(blockTags+",div")).filter(e=>{
            if(e.localName==="div"&&e.querySelector(blockTags+",div,section,table"))return false;
            if(["li","blockquote"].includes(e.localName)&&e.querySelector(blockTags))return false;
            if(!r.intersectsNode(e))return false;
            const q=document.createRange();q.selectNodeContents(e);
            const start=r.cloneRange(),end=r.cloneRange(),qs=q.cloneRange(),qe=q.cloneRange();
            start.collapse(true);end.collapse(false);qs.collapse(true);qe.collapse(false);
            return start.compareBoundaryPoints(Range.START_TO_START,qe)<0&&end.compareBoundaryPoints(Range.START_TO_START,qs)>0;
        });
        const result=candidates;
        return result.filter(e=>!result.some(other=>other!==e&&other.contains(e)&&/^(p|h[1-6])$/.test(other.localName)));
    }
    function unwrap(el) {
        const parent=el.parentNode;if(!parent)return;
        // Preserve named anchors instead of silently dropping link targets.
        if(el.id){const anchor=$("span");anchor.id=el.id;parent.insertBefore(anchor,el);}
        while(el.firstChild)parent.insertBefore(el.firstChild,el);
        parent.removeChild(el);
    }
    function cleanTypography(el,heading) {
        const items=[el,...el.querySelectorAll("*")];
        for(const n of items) {
            for(const prop of ["font","font-family","font-size","font-weight","font-style","line-height","text-transform","letter-spacing"])
                n.style?.removeProperty(prop);
            if(n.style&&!n.getAttribute("style"))n.removeAttribute("style");
            if(n.localName==="font"){unwrap(n);continue;}
            if(heading&&(n===el||n.localName==="span"))n.removeAttribute("class");
            if(n!==el&&/^(h[1-6]|p|div)$/.test(n.localName)) {
                if(n.previousSibling&&n.textContent&&!/^\s/.test(n.textContent))n.parentNode.insertBefore(document.createTextNode(" "),n);
                unwrap(n);
            }
        }
    }
    function formatBlocks(tag) {
        if(!/^(p|h[1-6]|blockquote|pre)$/.test(tag))throw new Error("Недопустимый тип абзаца.");
        const blocks=selectedBlocks();if(!blocks.length){if(!document.execCommand("formatBlock",false,tag))throw new Error("Установите курсор в абзац.");return;}
        const newBlocks=[];
        for(const old of blocks) {
            if(!body.contains(old))continue;
            if(old.localName===tag){
                if(tag==="p"){cleanTypography(old,true);old.removeAttribute("class");}
                newBlocks.push(old);continue;
            }
            const next=$(tag);
            if(old.localName==="li"){
                // Keep list semantics; a heading is nested inside the list item.
                const nested=Array.from(old.children).filter(e=>["ol","ul"].includes(e.localName));
                for(const n of Array.from(old.childNodes))if(!nested.includes(n))next.appendChild(n);
                old.insertBefore(next,old.firstChild);
            }else{
                for(const attr of Array.from(old.attributes))next.setAttributeNS(attr.namespaceURI,attr.name,attr.value);
                while(old.firstChild)next.appendChild(old.firstChild);
                old.replaceWith(next);
            }
            if(tag==="p"||/^h[1-6]$/.test(tag)||/^h[1-6]$/.test(old.localName))cleanTypography(next,true);
            if(!next.firstChild)next.appendChild($("br"));
            newBlocks.push(next);
        }
        if(newBlocks.length){
            const r=document.createRange();r.setStart(newBlocks[0],0);r.setEnd(newBlocks.at(-1),newBlocks.at(-1).childNodes.length);
            const sel=window.getSelection();sel.removeAllRanges();sel.addRange(r);savedRange=r.cloneRange();
        }
    }
    function selectRange(r){const s=window.getSelection();s.removeAllRanges();s.addRange(r);savedRange=r.cloneRange();}
    function removeListPrefix(block){
        const walker=document.createTreeWalker(block,NodeFilter.SHOW_TEXT);const nodes=[];
        let n,text="";while((n=walker.nextNode())){nodes.push(n);text+=n.data;if(text.length>120)break;}
        const m=text.match(/^[\s\u00a0\u200b\ufeff]*(?:(?:\(?[0-9]{1,4}[.)])|[•●○▪■◦‣◆◇►▶▸‐‑‒–—―−﹣－\-])(?:[\s\u00a0\u200b\ufeff]+|(?=[\p{L}]))/u);
        if(!m)return;
        let left=m[0].length;for(const t of nodes){const count=Math.min(left,t.length);t.deleteData(0,count);left-=count;if(!left)break;}
    }
    function listTypography(root){
        for(const n of [root,...root.querySelectorAll("span,font,p,li")]){
            if(n.hasAttribute("data-bf-style"))continue;
            n.style.removeProperty("font-family");n.style.removeProperty("font");
            if(!n.getAttribute("style"))n.removeAttribute("style");
            if(n.localName==="font"){n.removeAttribute("face");if(!n.attributes.length)unwrap(n);}
            else if(n.localName==="span"&&!n.attributes.length)unwrap(n);
        }
    }
    // Turn inline runs separated by actual line breaks into real XHTML
    // paragraphs, moving the existing nodes (including links and anchors).
    const paragraphContainers="body,div,section,article,aside,blockquote,td,th,li,nav,figure";
    const structuralChildren=new Set(["p","h1","h2","h3","h4","h5","h6","div","section","article","aside","blockquote","pre","ol","ul","dl","table","figure","figcaption","caption","hr","nav","script","style","address","header","footer","details","form"]);
    function rangeHits(range,node){
        if(!range)return true;
        if(!range.intersectsNode(node))return false;
        if(range.collapsed)return node===range.startContainer||node.contains?.(range.startContainer)||
            (node.parentNode===range.startContainer&&Array.prototype.indexOf.call(node.parentNode.childNodes,node)===range.startOffset);
        const q=document.createRange();q.selectNode(node);
        const start=range.cloneRange(),end=range.cloneRange(),qs=q.cloneRange(),qe=q.cloneRange();
        start.collapse(true);end.collapse(false);qs.collapse(true);qe.collapse(false);
        return start.compareBoundaryPoints(Range.START_TO_START,qe)<0&&end.compareBoundaryPoints(Range.START_TO_START,qs)>0;
    }
    function keepBreakAnchor(br,p){
        if(br.id){const a=$("span");a.id=br.id;p.appendChild(a);}
        br.remove();
    }
    function wrapInlineRuns(parent,range=null){
        const groups=[];let nodes=[];
        function finish(){
            if(nodes.some(n=>n.nodeType===Node.ELEMENT_NODE||n.nodeType===Node.TEXT_NODE&&n.data.trim())&&
               nodes.some(n=>rangeHits(range,n)))groups.push(nodes);
            nodes=[];
        }
        for(const n of Array.from(parent.childNodes)){
            if(n.nodeType===Node.ELEMENT_NODE&&(n.namespaceURI===XHTML&&structuralChildren.has(n.localName))){finish();continue;}
            nodes.push(n);if(n.localName==="br")finish();
        }
        finish();const made=[];
        for(const group of groups){
            const p=$("p");parent.insertBefore(p,group[0]);
            for(const n of group){if(n.localName==="br")keepBreakAnchor(n,p);else p.appendChild(n);}
            if(!p.textContent.trim()&&!p.querySelector("img,svg,math,br,object"))p.appendChild($("br"));
            made.push(p);
        }
        return made;
    }
    function splitParagraphBreaks(p){
        if(!Array.from(p.children).some(n=>n.localName==="br"))return [];
        // A solitary trailing placeholder br is not a second paragraph.
        if(p.childNodes.length===1&&p.firstChild.localName==="br")return [];
        const parts=[];let part=p.cloneNode(false);
        for(const n of Array.from(p.childNodes)){
            if(n.localName==="br"){
                keepBreakAnchor(n,part);
                if(!part.childNodes.length)part.appendChild($("br"));
                parts.push(part);part=p.cloneNode(false);part.removeAttribute("id");
            }else part.appendChild(n);
        }
        if(part.childNodes.length||!parts.length)parts.push(part);
        p.replaceWith(...parts);return parts;
    }
    function selectedListItems(){
        const range=cursorRange()||savedRange;if(!range)return [];
        if(range.collapsed){const item=elementAtCaret()?.closest("li");return item?[item]:[];}
        const items=new Set();
        for(const b of selectedBlocks()){const item=b.closest("li");if(item)items.add(item);}
        for(const part of selectedTextParts(range)){const item=part.n.parentElement.closest("li");if(item)items.add(item);}
        return Array.from(items).filter(li=>li.parentElement?.matches("ol,ul"));
    }
    function preserveId(id,node){
        if(!id||!node)return;
        if(node.nodeType===Node.ELEMENT_NODE&&!node.id&&node.localName==="p")node.id=id;
        else{
            const anchor=$("span");anchor.id=id;
            if(node.localName==="p")node.prepend(anchor);else node.before(anchor);
        }
    }
    function unlistItems(items){
        const groups=new Map();
        for(const li of items){const parent=li.parentElement;if(!parent?.matches("ul,ol"))continue;if(!groups.has(parent))groups.set(parent,new Set());groups.get(parent).add(li);}
        const depth=e=>{let n=0;while(e.parentElement){++n;e=e.parentElement;}return n;};
        const made=[];
        for(const [list,chosen] of Array.from(groups).sort((a,b)=>depth(b[0])-depth(a[0]))){
            if(!body.contains(list))continue;
            const children=Array.from(list.childNodes),all=Array.from(list.children).filter(n=>n.localName==="li"),ordered=list.localName==="ol";
            const step=list.hasAttribute("reversed")?-1:1;
            let number=list.hasAttribute("start")?list.start:step<0?all.length:1;
            const numbers=new Map();for(const li of all){if(li.hasAttribute("value"))number=li.value;numbers.set(li,number);number+=step;}
            const output=document.createDocumentFragment();let remaining=null,firstOutput=null;
            for(const n of children){
                if(n.nodeType!==Node.ELEMENT_NODE||n.localName!=="li"){
                    if(n.nodeType!==Node.TEXT_NODE||n.data.trim())(remaining||output).appendChild(n);
                    continue;
                }
                if(!chosen.has(n)){
                    if(!remaining){remaining=list.cloneNode(false);remaining.removeAttribute("id");if(ordered)remaining.setAttribute("start",String(numbers.get(n)));output.appendChild(remaining);firstOutput||=remaining;}
                    remaining.appendChild(n);continue;
                }
                remaining=null;wrapInlineRuns(n);
                if(!n.children.length){const p=$("p");p.appendChild($("br"));n.appendChild(p);}
                const first=n.firstElementChild;
                for(const attr of Array.from(n.attributes)){
                    if(attr.localName==="value"||attr.localName==="id")continue;
                    if(first&&!first.hasAttributeNS(attr.namespaceURI,attr.localName))first.setAttributeNS(attr.namespaceURI,attr.name,attr.value);
                }
                // Resolve the ID before detaching the li, and keep nested lists
                // as blocks rather than nesting them inside a paragraph.
                if(n.id)preserveId(n.id,first);
                for(const child of Array.from(n.childNodes)){
                    if(child.nodeType===Node.ELEMENT_NODE){firstOutput||=child;if(child.localName==="p")made.push(child);}
                    output.appendChild(child);
                }
                n.remove();
            }
            if(list.id&&firstOutput){
                if(firstOutput.matches("ol,ul")&&!firstOutput.id)firstOutput.id=list.id;
                else preserveId(list.id,firstOutput);
            }
            list.replaceWith(output);
        }
        return made.filter(p=>body.contains(p));
    }
    function selectParagraphs(paragraphs){
        if(!paragraphs.length)return;
        paragraphs.sort((a,b)=>a===b?0:a.compareDocumentPosition(b)&Node.DOCUMENT_POSITION_FOLLOWING?-1:1);
        const r=document.createRange();r.setStart(paragraphs[0],0);r.setEnd(paragraphs.at(-1),paragraphs.at(-1).childNodes.length);selectRange(r);
    }
    function paragraphsFromSelection(range=cursorRange()||savedRange,scope=body){
        if(!range)return 0;
        const items=selectedListItems().filter(li=>scope.contains(li));
        if(items.length){const p=unlistItems(items);selectParagraphs(p);return p.length;}
        const made=[];
        const paragraphs=Array.from(scope.querySelectorAll("p")).filter(p=>rangeHits(range,p)&&!p.closest("pre"));
        for(const p of paragraphs)made.push(...splitParagraphBreaks(p));
        if(made.length){selectParagraphs(made);return made.length;}
        // Range can shift as paragraphs are split. Only wrap bare inline runs
        // in eligible containers; do not recast captions/tables/headings.
        const containers=[scope,...scope.querySelectorAll(paragraphContainers)].filter(e=>e.matches(paragraphContainers)&&!e.closest("pre")&&
            (e===scope||rangeHits(range,e)));
        for(const e of containers)if(body.contains(e))made.push(...wrapInlineRuns(e,range));
        selectParagraphs(made);return made.length;
    }
    function makeList(ordered,marker=null){
        const name=ordered?"insertOrderedList":"insertUnorderedList",tag=ordered?"ol":"ul";
        const blocks=selectedBlocks(),was=document.queryCommandState(name);
        if(marker!==null&&!(marker in markerStyles))throw new Error("Неизвестный маркер.");
        const items=selectedListItems();
        if(marker===null&&items.length&&items.every(li=>li.parentElement.localName===tag)&&
            (was||blocks.length&&blocks.every(b=>b.closest("li")&&items.includes(b.closest("li"))))){
            selectParagraphs(unlistItems(items));return;
        }
        if(!was||marker!==null){
            // Chromium's native list conversion synthesizes font-family spans to
            // preserve appearance. Use XHTML paragraphs inside list items instead.
            if(blocks.length&&blocks.every(b=>b.localName==="p"&&!b.closest("li")&&b.parentElement===blocks[0].parentElement)&&
                blocks.slice(1).every((b,i)=>blocks[i].nextElementSibling===b)){
                const list=$(tag);blocks[0].before(list);
                for(const b of blocks){removeListPrefix(b);listTypography(b);const li=$("li");li.appendChild(b);list.appendChild(li);}
                if(marker!==null)list.style.listStyleType=markerStyles[marker];
                const r=document.createRange();r.setStart(blocks[0],0);r.setEnd(blocks.at(-1),blocks.at(-1).childNodes.length);selectRange(r);return;
            }
            const r=cursorRange(),multi=r&&!r.collapsed;
            for(const b of blocks){removeListPrefix(b);listTypography(b);}
            if(multi&&blocks.length){const x=document.createRange();x.setStart(blocks[0],0);x.setEnd(blocks.at(-1),blocks.at(-1).childNodes.length);selectRange(x);}
            else rememberSelection();
        }
        if(!was||marker===null){
            if(!document.execCommand(name,false,null))throw new Error("Невозможно создать список.");
        }
        const r=cursorRange()||savedRange,lists=new Set();
        const current=elementAtCaret()?.closest(tag);if(current)lists.add(current);
        if(r)for(const l of body.querySelectorAll(tag))if(r.intersectsNode(l))lists.add(l);
        for(const l of lists){
            if(marker!==null)l.style.listStyleType=markerStyles[marker];
            for(const li of Array.from(l.children).filter(e=>e.localName==="li")){
                listTypography(li);
                // Direct text and inline children receive the p style too.
                if(!li.querySelector(":scope > p,:scope > h1,:scope > h2,:scope > h3,:scope > h4,:scope > h5,:scope > h6,:scope > div")){
                    const p=$("p");for(const n of Array.from(li.childNodes))if(!["ol","ul","table"].includes(n.localName))p.appendChild(n);
                    if(p.childNodes.length)li.insertBefore(p,li.firstChild);
                }
            }
        }
    }
    function numberList(mode){
        const item=elementAtCaret()?.closest("li"),current=item?.parentElement;
        if(!current||current.localName!=="ol")throw new Error("Установите курсор в нумерованный список.");
        const items=Array.from(current.children).filter(e=>e.localName==="li");
        if(mode==="restart"){current.setAttribute("start","1");for(const li of items)li.removeAttribute("value");return;}
        if(mode==="nest"){
            const previous=item.previousElementSibling;if(!previous||previous.localName!=="li")throw new Error("Нет предыдущего пункта.");
            let nested=Array.from(previous.children).find(e=>e.localName==="ul");if(!nested){nested=$("ul");previous.appendChild(nested);}
            item.removeAttribute("value");nested.appendChild(item);placeCaret(item);return;
        }
        // Only continue the previous ordered list in the same container, not a
        // list inside another paragraph or another table cell.
        let previous=current.previousElementSibling;while(previous&&previous.localName!=="ol")previous=previous.previousElementSibling;
        if(!previous)throw new Error("В этом разделе нет предыдущего нумерованного списка.");
        const prevItems=Array.from(previous.children).filter(e=>e.localName==="li"),step=previous.hasAttribute("reversed")?-1:1;
        let n=previous.hasAttribute("start")?previous.start:(step<0?prevItems.length:1);
        for(const li of prevItems){if(li.hasAttribute("value"))n=li.value;n+=step;}
        current.setAttribute("start",String(n));if(step<0)current.setAttribute("reversed","reversed");else current.removeAttribute("reversed");
        for(const li of items)li.removeAttribute("value");
    }
    function nestBullets(){
        const e=elementAtCaret(),list=e?.closest("ul,ol");if(!list||list.localName!=="ul")throw new Error("Установите курсор в маркированный список.");
        const previous=list.previousElementSibling;
        if(!previous||previous.localName!=="ol")throw new Error("Перед списком должен находиться нумерованный пункт.");
        const item=Array.from(previous.children).filter(e=>e.localName==="li").at(-1);if(!item)throw new Error("Нет предыдущего пункта.");
        item.appendChild(list);placeCaret(list);
    }
    function selectedTextParts(range){
        const nodes=[];const walker=document.createTreeWalker(body,NodeFilter.SHOW_TEXT);let n;
        while((n=walker.nextNode())){
            if(!range.intersectsNode(n)||n.parentElement.closest("script,style,textarea"))continue;
            const start=n===range.startContainer?range.startOffset:0,end=n===range.endContainer?range.endOffset:n.length;
            if(end>start)nodes.push({n,start,end,text:n.data.slice(start,end)});
        }return nodes;
    }
    function textCase(mode){
        const r=cursorRange()||savedRange;if(!r)throw new Error("Выделите текст.");
        if(r.collapsed){
            const n=r.startContainer;if(n.nodeType!==Node.TEXT_NODE)throw new Error("Выделите текст.");
            let a=r.startOffset,b=a;while(a>0&&/[\p{L}\p{N}]/u.test(n.data[a-1]))a--;
            while(b<n.length&&/[\p{L}\p{N}]/u.test(n.data[b]))b++;
            if(a===b)throw new Error("Выделите текст.");
            r.setStart(n,a);r.setEnd(n,b);
        }
        const parts=selectedTextParts(r);let capital=true,previousBlock=null;
        for(const p of parts){
            const block=p.n.parentElement.closest(blockTags+",td,th,div")||body;
            if(block!==previousBlock){capital=true;previousBlock=block;}
            let changed="";
            for(const ch of p.text){
                if(mode==="upper")changed+=ch.toUpperCase();
                else if(mode==="lower")changed+=ch.toLowerCase();
                else if(mode==="sentence"){
                    if(/[\p{L}]/u.test(ch)){changed+=capital?ch.toUpperCase():ch.toLowerCase();capital=false;}
                    else{changed+=ch;if(/[.!?…]/u.test(ch))capital=true;}
                }else throw new Error("Неизвестный регистр.");
            }
            p.n.replaceData(p.start,p.end-p.start,changed);p.end=p.start+changed.length;
        }
        if(parts.length){const out=document.createRange();out.setStart(parts[0].n,parts[0].start);out.setEnd(parts.at(-1).n,parts.at(-1).end);selectRange(out);}
    }
    function joinBlocks(first,second){
        if(!first||!second||first.parentNode!==second.parentNode)return false;
        if(!/^(p|h[1-6])$/.test(first.localName)||!/^(p|h[1-6])$/.test(second.localName))return false;
        if(first.lastChild?.localName==="br")first.lastChild.remove();
        // Importers frequently put the first paragraph's font on its final span,
        // rather than the paragraph itself. Inherit that typography as well.
        let target=first,last=first.lastElementChild;
        if(last===first.lastChild&&last?.matches("span,font")&&!last.querySelector("a")&&(last.hasAttribute("style")||last.hasAttribute("class")||last.localName==="font"))target=last;
        const offset=target.childNodes.length;
        if(second.id){const anchor=$("span");anchor.id=second.id;target.appendChild(anchor);}
        for(const n of Array.from(second.querySelectorAll("span,font,a"))){
            n.removeAttribute("style");n.removeAttribute("class");n.removeAttribute("data-bf-style");if(n.localName==="font")unwrap(n);
        }
        while(second.firstChild)target.appendChild(second.firstChild);
        second.remove();
        const r=document.createRange();r.setStart(target,offset);r.collapse(true);selectRange(r);
        return true;
    }
    function joinAtCaret(back){
        const r=cursorRange();if(!r?.collapsed)return false;
        const b=elementAtCaret()?.closest("p,h1,h2,h3,h4,h5,h6");if(!b)return false;
        const q=document.createRange();q.selectNodeContents(b);
        if(back)q.setEnd(r.startContainer,r.startOffset);else q.setStart(r.endContainer,r.endOffset);
        if(q.toString()||q.cloneContents().querySelector("img,svg,table,hr"))return false;
        const first=back?b.previousElementSibling:b,second=back?b:b.nextElementSibling;
        if(!first||!second||!/^p$/.test(second.localName)||!/^(p|h[1-6])$/.test(first.localName))return false;
        for(let n=first.nextSibling;n&&n!==second;n=n.nextSibling)if(n.nodeType!==Node.TEXT_NODE||n.data.trim())return false;
        flush();rememberViewport(history[index]);const result=joinBlocks(first,second);if(result)flush();return result;
    }
    function repairParagraphs(){
        const blocks=selectedBlocks();let count=0,first=blocks[0];
        for(const next of blocks.slice(1)){
            if(first?.localName==="p"&&next.localName==="p"&&first.nextElementSibling===next
               &&/[\p{L}\p{N},]$/u.test(first.textContent.trim())&&/^\p{Ll}/u.test(next.textContent.trim())){
                if(!/\s$/.test(first.textContent))first.appendChild(document.createTextNode(" "));
                if(joinBlocks(first,next)){++count;continue;}
            }
            first=next;
        }
        return count;
    }
    let paragraphReview=null;
    function reviewCandidate(a,b){
        return a&&b&&body.contains(a)&&body.contains(b)&&a.localName==="p"&&b.localName==="p"&&a.nextElementSibling===b&&
            !a.closest(".bf-navigation,pre")&&!b.closest(".bf-navigation,pre")&&!a.querySelector("img,svg,table,hr")&&!b.querySelector("img,svg,table,hr")&&
            /[\p{L}\p{N},]$/u.test(a.textContent.trim())&&/^\p{Ll}/u.test(b.textContent.trim());
    }
    function reviewParagraphs(operation){
        if(operation==="start"){
            restoreSelection();flush();
            const r=cursorRange(),selected=r&&!r.collapsed?new Set(selectedBlocks()):null;
            const pairs=Array.from(body.querySelectorAll("p")).filter(a=>(!selected||selected.has(a)&&selected.has(a.nextElementSibling))&&reviewCandidate(a,a.nextElementSibling)).map(a=>[a,a.nextElementSibling]);
            paragraphReview={pairs,pos:0,count:0,total:pairs.length};
        }
        const state=paragraphReview;if(!state)return {ok:false,error:"Сеанс проверки завершён."};
        const clean=()=>{state.pairs=state.pairs.filter(([a,b])=>reviewCandidate(a,b));state.pos=Math.max(0,state.pos);};
        function join(){
            const [a,b]=state.pairs[state.pos]||[];
            if(!reviewCandidate(a,b))return false;
            flush();if(!/\s$/.test(a.textContent))a.appendChild(document.createTextNode(" "));
            if(joinBlocks(a,b)){++state.count;for(const pair of state.pairs)if(pair[0]===b)pair[0]=a;state.pairs.splice(state.pos,1);flush();return true;}
            return false;
        }
        clean();
        if(operation==="previous")state.pos=Math.max(0,state.pos-1);
        else if(operation==="next")state.pos++;
        else if(operation==="join")join();
        else if(operation==="all"){
            // Apply all remaining candidates, including ones skipped earlier.
            state.pos=0;while(state.pos<state.pairs.length){if(!join())state.pos++;clean();}
        }
        clean();
        if(operation==="stop"||state.pos>=state.pairs.length){
            const result={ok:true,done:true,count:state.count,total:state.total};paragraphReview=null;return result;
        }
        const [a,b]=state.pairs[state.pos],r=document.createRange();
        r.setStart(a,0);r.setEnd(b,b.childNodes.length);selectRange(r);a.scrollIntoView({block:"center",behavior:"instant"});
        return {ok:true,done:false,count:state.count,total:state.total,index:state.pos+1,remaining:state.pairs.length,previous:state.pos>0,first:a.textContent.trim(),second:b.textContent.trim()};
    }
    // Minimal compatibility adapter for trusted local scripts that use the
    // conventional FBE Run() entry and message/undo helpers. MSHTML TextRange,
    // ActiveX and legacy HTML dialog files are deliberately not emulated.
    function runLocalScript(source){
        if(composing)return {ok:false,error:"Завершите ввод текста."};
        restoreSelection();flush();
        const before=history.slice(),at=index;let modalResult=1,status="";
        const alertBox=message=>{window.alert(String(message));modalResult=1;};
        const ask=message=>{const yes=window.confirm(String(message));modalResult=yes?6:7;return yes;};
        const input=(message,value)=>{const answer=window.prompt(String(message),String(value??""));modalResult=answer===null?2:1;return answer;};
        const fail=name=>{throw new Error("API FBE «"+name+"» требует адаптации для XHTML / Qt WebEngine.");};
        const external=new Proxy({
            BeginUndoUnit(){},EndUndoUnit(){},GetNBSP:()=>"\u00a0",MsgBox:alertBox,AskYesNo:ask,
            InputBox:(message,title,value)=>input(message,value)??"",GetModalResult:()=>modalResult,
            SetStatusBarText:message=>{status=String(message);}
        },{get(o,k){if(k in o)return o[k];return ()=>fail(String(k));}});
        const doc=new Proxy(document,{get(o,k){
            if(k==="getElementById")return id=>o.getElementById(id)||(id==="fbw_body"?body:null);
            if(k==="createElement")return name=>o.createElementNS(XHTML,String(name).toLowerCase());
            if(k==="selection")return {createRange:()=>fail("document.selection.createRange (MSHTML TextRange)")};
            const v=Reflect.get(o,k,o);return typeof v==="function"?v.bind(o):v;
        }});
        const wf=new Proxy(window,{get(o,k){
            if(k==="document")return doc;if(k==="external")return external;
            if(k==="showModalDialog"||k==="showModelessDialog"||k==="ActiveXObject")return ()=>fail(String(k));
            if(k==="window"||k==="self")return wf;
            const v=Reflect.get(o,k,o);return typeof v==="function"?v.bind(o):v;
        }});
        const previousRemove=Object.getOwnPropertyDescriptor(Node.prototype,"removeNode");
        try{
            if(!previousRemove)Object.defineProperty(Node.prototype,"removeNode",{configurable:true,value:function(deep){
                if(!this.parentNode)return this;if(deep===false&&this.nodeType===Node.ELEMENT_NODE)unwrap(this);else this.remove();return this;
            }});
            const result=new Function("document","window","BookForge","MsgBox","AskYesNo","InputBox","alert","confirm","prompt","showModalDialog","ActiveXObject","IDOK","IDCANCEL","IDYES","IDNO",
                String(source)+"\n;return typeof Run === 'function' ? Run() : undefined;")(
                doc,wf,globalThis.BookForge,alertBox,ask,(message,value,result)=>{const answer=input(message,value);if(result)result.$=answer??"";return modalResult;},
                alertBox,ask,input,()=>fail("showModalDialog"),()=>fail("ActiveXObject"),1,2,6,7);
            if(result&&typeof result.then==="function")throw new Error("Асинхронные Run() пока не поддерживаются.");
            // Collapse the script's DOM operations into one undo step.
            history=before;index=at;flush();
            return {ok:true,status};
        }catch(e){
            history=before;index=at;clearCellSelection();selectedImage=null;selectedRule=null;applyHistory(history[index]);++revision;
            return {ok:false,error:String(e.message||e)};
        }finally{
            if(!previousRemove)delete Node.prototype.removeNode;
        }
    }
    function wordRange(){
        const r=cursorRange()||savedRange;if(!r||!r.collapsed)return r;
        const a=elementAtCaret()?.closest("a");if(a){const q=document.createRange();q.selectNodeContents(a);return q;}
        const n=r.startContainer;if(n.nodeType!==Node.TEXT_NODE)return r;
        let l=r.startOffset,h=l;while(l>0&&/[\p{L}\p{N}]/u.test(n.data[l-1]))--l;while(h<n.length&&/[\p{L}\p{N}]/u.test(n.data[h]))++h;
        const q=document.createRange();q.setStart(n,l);q.setEnd(n,h);return q;
    }
    function applyTextProperty(prop,value){
        const r=wordRange();if(!r||r.collapsed){const b=selectedBlocks()[0];if(!b)throw new Error("Выделите текст.");b.style.setProperty(prop,value,"important");return;}
        const parts=selectedTextParts(r),spans=[];
        for(const p of parts){const q=document.createRange();q.setStart(p.n,p.start);q.setEnd(p.n,p.end);
            const span=$("span");span.style.setProperty(prop,value,"important");span.setAttribute("data-bf-style","1");q.surroundContents(span);spans.push(span);}
        if(spans.length){const q=document.createRange();q.setStartBefore(spans[0]);q.setEndAfter(spans.at(-1));selectRange(q);}
    }
    function styledInline(){
        const r=cursorRange()||savedRange;let e=elementAtCaret();
        if(r&&r.startContainer.nodeType===Node.ELEMENT_NODE){
            const n=r.startContainer.childNodes[r.startOffset]||r.startContainer.childNodes[r.startOffset-1];
            if(n&&n.nodeType===Node.ELEMENT_NODE&&n.matches("span,a,font"))e=n;
        }
        return e?.closest("span,a,font,[style]:not(p,h1,h2,h3,h4,h5,h6,li,td,th,div,body,table)");
    }
    function styleInfo(){
        const e=elementAtCaret(),b=e?.closest(blockTags+",td,th"),i=styledInline();
        return {tag:b?.localName||e?.localName||"",inlineTag:i?.localName||"",blockClass:b?.getAttribute("class")||"",inlineClass:i?.getAttribute("class")||"",
            blockStyle:b?.getAttribute("style")||"",inlineStyle:i?.getAttribute("style")||"",inlineId:i?.id||""};
    }
    // Resolve the actual rules of the loaded chapter, rather than guessing from
    // a class name in a different (possibly unused) stylesheet. Source indices
    // disambiguate repeated selectors, including rules inside @media.
    function currentStyleRules(files,target){
        let e;
        if(target&&Array.isArray(target.path)){
            e=body;for(const index of target.path){e=e.children[index];if(!e)return [];}
            if(e.localName!==target.tag)return [];
        }else{
            const mark=sourceTarget();
            e=body;for(const index of mark.path||[]){e=e.children[index];if(!e)return [];}
            if(!mark.tag)return [];
        }
        const ancestors=[];for(let n=e;n;n=n.parentElement)ancestors.push(n);
        const sheets=new Map(), visited=new Set(), visitedSheets=new Set();
        function pathOf(href){
            try{const u=new URL(href);return u.protocol==="bookforge:"&&u.hostname==="book"?decodeURIComponent(u.pathname.slice(1)):"";}catch{return "";}
        }
        const mediaActive=m=>!m||!m.mediaText||matchMedia(m.mediaText).matches;
        function scanSheet(sheet,active){
            if(!sheet||sheet.ownerNode===originalStyle||sheet.disabled||!active||!mediaActive(sheet.media)||visitedSheets.has(sheet))return;
            visitedSheets.add(sheet);
            // The same file may be linked or imported more than once; retain
            // only one mapping to its source rules.
            const path=pathOf(sheet.href);
            const known=path&&Object.hasOwn(files,path);
            if(known&&visited.has(path))return;
            if(known)visited.add(path);
            const rules=[];
            function walk(list,on){
                for(const rule of list){
                    if(rule.type===CSSRule.IMPORT_RULE){
                        scanSheet(rule.styleSheet,on&&mediaActive(rule.media)&&(!rule.supportsText||CSS.supports(rule.supportsText)));
                    }else if(typeof rule.selectorText==="string"&&rule.style){
                        rules.push({selector:rule.selectorText,on});
                    }else if(rule.cssRules){
                        // Container queries are context-dependent; do not offer
                        // them as active automatically. Their rules still count
                        // for the source occurrence mapping.
                        const kind=rule.constructor.name;
                        walk(rule.cssRules,on&&(kind==="CSSMediaRule"?mediaActive(rule.media):kind==="CSSSupportsRule"?CSS.supports(rule.conditionText):kind==="CSSLayerBlockRule"));
                    }
                }
            }
            try{walk(sheet.cssRules,true);if(known)sheets.set(path,rules);}catch{/* inaccessible sheet */}
        }
        for(const sheet of document.styleSheets)scanSheet(sheet,true);
        const out=[], probe=new CSSStyleSheet();
        for(const [path,rules] of sheets){
            const source=new Map(), actual=new Map();
            for(const [index,selector] of files[path].entries()){
                if(selector.startsWith("@"))continue;
                try{
                    probe.insertRule(selector+" {}",0);
                    const normalized=probe.cssRules[0].selectorText;probe.deleteRule(0);
                    if(!normalized)continue;
                    if(!source.has(normalized))source.set(normalized,[]);
                    source.get(normalized).push(index);
                }catch{/* preserve unsupported syntax in source */}
            }
            for(const rule of rules){
                if(!actual.has(rule.selector))actual.set(rule.selector,[]);
                actual.get(rule.selector).push(rule);
            }
            for(const [selector,list] of actual){
                const indices=source.get(selector);
                // Do not guess when the CSSOM and the source disagree.
                if(!indices||indices.length!==list.length)continue;
                let distance=-1;
                try{distance=ancestors.findIndex(n=>n.matches(selector));}catch{continue;}
                if(distance<0)continue;
                const element=ancestors[distance];
                // Prefer a rule naming this element's own class or ID over
                // generic tag rules (e.g. .caption rather than p).
                const tokens=[...Array.from(element.classList,c=>"."+CSS.escape(c)),...(element.id?["#"+CSS.escape(element.id)]:[])];
                const named=tokens.some(token=>{
                    let pos=selector.indexOf(token);
                    while(pos>=0){
                        if(!/[\w\p{L}\p{N}_-]/u.test(selector[pos+token.length]||""))return true;
                        pos=selector.indexOf(token,pos+token.length);
                    }
                    return false;
                });
                list.forEach((rule,i)=>{if(rule.on)out.push({path,index:indices[i],distance,named,tag:element.localName});});
            }
        }
        return out.sort((a,b)=>a.distance-b.distance||Number(b.named)-Number(a.named));
    }
    function clearInline(){
        const r=cursorRange()||savedRange;
        let nodes=r&&!r.collapsed?Array.from(body.querySelectorAll("span,font,a,em[style],strong[style],b[style],i[style],u[style],s[style],sub[style],sup[style],small[style],mark[style],code[style]")).filter(e=>r.intersectsNode(e)):[styledInline()].filter(Boolean);
        // Keep semantic tags, links, and named anchors, but remove local presentation.
        for(const e of nodes.reverse()){
            e.removeAttribute("class");e.removeAttribute("style");e.removeAttribute("data-bf-style");
            if(e.localName==="font"){e.removeAttribute("face");e.removeAttribute("color");e.removeAttribute("size");}
            if((e.localName==="font"||e.localName==="span")&&!e.attributes.length)unwrap(e);
        }
    }
    function styleClass(inline,value){
        value=String(value||"").trim();
        if(!inline){for(const b of selectedBlocks()){if(value)b.setAttribute("class",value);else b.removeAttribute("class");b.removeAttribute("style");}return;}
        const r=wordRange();if(!r)return;
        if(!value){clearInline();return;}
        const spans=[];for(const p of selectedTextParts(r)){const q=document.createRange();q.setStart(p.n,p.start);q.setEnd(p.n,p.end);const span=$("span");span.setAttribute("class",value);span.setAttribute("data-bf-style","1");q.surroundContents(span);spans.push(span);}
        if(spans.length){const q=document.createRange();q.setStartBefore(spans[0]);q.setEndAfter(spans.at(-1));selectRange(q);}
    }
    function localStyle(value){
        const inline=Boolean(value.inline),css=String(value.css||"").trim();
        const probe=$("span");probe.style.cssText=css;
        if(css&&!probe.style.length)throw new Error("Некорректные свойства CSS.");
        if(!inline){for(const b of selectedBlocks()){if(css)b.setAttribute("style",css);else b.removeAttribute("style");}return;}
        const e=styledInline();if(!css){clearInline();return;}if(e){e.setAttribute("style",css);return;}
        const r=wordRange();if(!r||r.collapsed)return;
        for(const p of selectedTextParts(r)){const q=document.createRange();q.setStart(p.n,p.start);q.setEnd(p.n,p.end);const span=$("span");if(css)span.setAttribute("style",css);q.surroundContents(span);}
    }
    function compactNamespaces(root){
        const NS="http://www.w3.org/2000/xmlns/";
        function visit(e,scope){
            const next=new Map(scope);
            for(const a of Array.from(e.attributes)){if(a.namespaceURI!==NS)continue;const key=a.localName==="xmlns"?"":a.localName;
                if((next.get(key)||"")===a.value)e.removeAttributeNS(NS,a.localName);else next.set(key,a.value);}
            for(const c of Array.from(e.children))visit(c,next);
        }visit(root,new Map([["xml","http://www.w3.org/XML/1998/namespace"]]));
    }
    function cssFontSize(value){
        if(!/^(?:[0-9]+(?:[.,][0-9]+)?)(?:pt|px|em|rem|%)$/.test(value))throw new Error("Введите размер: 12pt, 16px, 1.2em или 120%.");
        value=value.replace(",",".");
        if(!CSS.supports("font-size",value)||parseFloat(value)<=0||parseFloat(value)>500)throw new Error("Недопустимый размер шрифта.");
        applyTextProperty("font-size",value);
    }
    function currentImage(){
        if(selectedImage&&body.contains(selectedImage))return selectedImage;
        return null;
    }
    function imageProperties(){
        const img=currentImage();if(!img)return {};
        const cap=img.closest("figure")?.querySelector("figcaption")||(img.nextElementSibling?.classList.contains("bf-image-caption")?img.nextElementSibling:null);
        return {src:img.getAttribute("src")||"",alt:img.getAttribute("alt")||"",title:img.getAttribute("title")||"",
            width:img.getAttribute("width")||img.style.width||"",height:img.getAttribute("height")||img.style.height||"",caption:cap?.textContent||""};
    }
    function imageEdit(value){
        const img=currentImage();if(!img)throw new Error("Выберите изображение.");
        for(const k of ["width","height"]){const v=String(value[k]||"").trim();if(v&&!/^[0-9]+(?:\.[0-9]+)?(?:px|%)?$/.test(v))throw new Error("Размер изображения: число, px или %.");
        }
        for(const key of ["alt","title"])img.setAttribute(key,String(value[key]||""));
        for(const key of ["width","height"]){const v=String(value[key]||"").trim();img.removeAttribute(key);img.style.removeProperty(key);if(v){if(/^\d+$/.test(v))img.setAttribute(key,v);else img.style.setProperty(key,v);}}
        const caption=String(value.caption||"");let figure=img.closest("figure"),cap=figure?.querySelector("figcaption")||(img.nextElementSibling?.classList.contains("bf-image-caption")?img.nextElementSibling:null);
        if(caption){
            if(!figure){
                const parent=img.closest("p");
                // A figure is a block, never an invalid child of a paragraph.
                if(parent&&parent.textContent.trim()===""&&parent.querySelectorAll("img").length===1){figure=$("figure");parent.replaceWith(figure);figure.appendChild(parent);}
                else {if(!cap){cap=$("span");cap.className="bf-image-caption";img.after(cap);}cap.textContent=caption;return;}
            }
            if(!cap){cap=$("figcaption");figure.appendChild(cap);}cap.textContent=caption;
        }else if(cap)cap.remove();
    }
    function insertImage(value){
        if(!value||!value.src||/^(?:[a-z][a-z0-9+.-]*:|\/)/i.test(value.src))throw new Error("Нужен локальный ресурс EPUB.");
        const img=$("img");img.setAttribute("src",value.src);img.setAttribute("alt",String(value.alt||""));
        if(value.title)img.setAttribute("title",value.title);
        img.style.maxWidth="100%";
        const r=cursorRange()||savedRange;if(!r)throw new Error("Установите курсор.");
        // Insert without replacing a selected paragraph.
        r.collapse(false);r.insertNode(img);selectedImage=img;
        const sel=document.createRange();sel.selectNode(img);selectRange(sel);
    }
    function splitLocation(){
        restoreSelection();const r=cursorRange();if(!r)return {ok:false,error:"Установите курсор в главе."};
        let n=r.startContainer.nodeType===Node.ELEMENT_NODE?r.startContainer:r.startContainer.parentElement;
        // A split is a safe block boundary, not inside a table or list.
        if(n.closest("table,ol,ul,figure"))n=n.closest("table,ol,ul,figure");
        else n=n.closest("p,h1,h2,h3,h4,h5,h6,blockquote,pre")||n;
        if(n===body)return {ok:false,error:"Выберите начало абзаца, с которого начнётся новый файл."};
        const path=[];for(let e=n;e!==body;e=e.parentElement)path.unshift(Array.from(e.parentElement.children).indexOf(e));return {ok:true,path,tag:n.localName};
    }
    function headings() {
        return Array.from(body.querySelectorAll("h1,h2,h3,h4,h5,h6")).filter(h=>h.textContent.trim()||h.querySelector("img"));
    }
    function replaceText(find,replacement,matchCase) {
        if(!find) throw new Error("Введите искомый текст.");
        restoreSelection(); flush();
        const walker=document.createTreeWalker(body,NodeFilter.SHOW_TEXT,{acceptNode:n =>
            n.parentElement.closest("script,style,textarea") ? NodeFilter.FILTER_REJECT : NodeFilter.FILTER_ACCEPT});
        let n, count=0;
        const escaped=find.replace(/[.*+?^${}()|[\]\\]/g,"\\$&");
        const re=new RegExp(escaped,matchCase?"gu":"giu");
        while((n=walker.nextNode())) {
            const text=n.data, next=text.replace(re,()=>{++count;return replacement;});
            if(next!==text)n.data=next;
        }
        flush(); return count;
    }
    // Keep the segmentation identical to BookTools::visualSegments. Search can
    // span inline tags, but cannot accidentally cross paragraphs/table cells.
    function searchableSegments() {
        const block = new Set("address article aside blockquote dd div dl dt fieldset figcaption figure footer form h1 h2 h3 h4 h5 h6 header hgroup hr li main nav ol p pre section table tbody td tfoot th thead tr ul br".split(" "));
        const skip = new Set(["script","style","textarea","template"]);
        const out=[]; let current={text:"",nodes:[]};
        const flush=()=>{if(current.text.length)out.push(current);current={text:"",nodes:[]};};
        function walk(n) {
            if(n.nodeType===Node.TEXT_NODE || n.nodeType===Node.CDATA_SECTION_NODE) {
                if(n.data.length){current.text+=n.data;current.nodes.push(n);}return;
            }
            if(n.nodeType!==Node.ELEMENT_NODE)return;
            if(n.namespaceURI!==XHTML||skip.has(n.localName)){flush();return;}
            const boundary=block.has(n.localName);
            if(boundary)flush();
            for(const child of n.childNodes)walk(child);
            if(boundary)flush();
        }
        walk(body);flush();return out;
    }
    function selectSearch(index,offset,length,expected) {
        cancelViewportRestore();
        const g=searchableSegments()[index];
        if(!g||offset<0||length<0||offset+length>g.text.length||g.text.slice(offset,offset+length)!==expected)return false;
        const at=(n,end)=>{
            let pos=0;
            for(let i=0;i<g.nodes.length;++i){
                const node=g.nodes[i],last=i===g.nodes.length-1,next=pos+node.data.length;
                if(n<next||(n===next&&(end||last)))return [node,n-pos];
                pos=next;
            }return null;
        };
        const a=at(offset,length===0),b=at(offset+length,true);
        if(!a||!b)return false;
        clearCellSelection();selectedRule=null;
        body.focus({preventScroll:true});
        const range=document.createRange();range.setStart(...a);range.setEnd(...b);
        const selection=window.getSelection();selection.removeAllRanges();selection.addRange(range);
        savedRange=range.cloneRange();
        const e=a[0].parentElement;if(e)e.scrollIntoView({block:"center",behavior:"instant"});
        return true;
    }
    function sourceTarget(){
        const r=cursorRange()||savedRange;
        let e=currentImage()||ruleAtCaret()||cellSelection?.start||elementAtCaret();
        if(!e||e===body||!body.contains(e))return {};
        if(r&&!r.collapsed&&r.startContainer===r.endContainer&&r.startContainer.nodeType===Node.ELEMENT_NODE&&r.endOffset===r.startOffset+1){
            const child=r.startContainer.childNodes[r.startOffset];if(child?.nodeType===Node.ELEMENT_NODE)e=child;
        }
        const path=[];for(let n=e;n!==body;n=n.parentElement)path.unshift(Array.from(n.parentElement.children).indexOf(n));
        return {path,tag:e.localName};
    }
    function selectSourceTarget(target){
        cancelViewportRestore();
        if(!target||!Array.isArray(target.path))return false;
        let e=body;for(const index of target.path){e=e.children[index];if(!e)return false;}
        if(e.localName!==target.tag)return false;
        clearCellSelection();selectedImage=e.localName==="img"?e:null;selectedRule=e.localName==="hr"?e:null;
        const range=document.createRange();
        if(e!==body&&["img","hr","svg","table"].includes(e.localName))range.selectNode(e);else range.selectNodeContents(e);
        if(target.select===false)range.collapse(true);selectRange(range);e.scrollIntoView({block:"center",behavior:"instant"});return true;
    }
    let contextElement=null;
    function elementPath(e){const path=[];for(let n=e;n&&n!==body;n=n.parentElement)path.unshift(Array.from(n.parentElement.children).indexOf(n));return path;}
    function elementProperties(tag){
        let e=elementAtCaret();if(tag==="table")e=cellAtCaret()?.closest("table");else if(tag==="img")e=currentImage();else if(tag==="span")e=styledInline();else e=e?.closest(blockTags+",td,th,figure,div,section");
        if(!e||e===body)return {};
        return {path:elementPath(e),tag:e.localName,id:e.id||"",className:e.getAttribute("class")||"",title:e.getAttribute("title")||"",style:e.getAttribute("style")||""};
    }
    function prepareContext(x,y){
        const hit=document.elementFromPoint(x,y);if(!hit||!body.contains(hit))return {};
        const cell=hit.closest("td,th"),image=hit.closest("img"),rule=hit.closest("hr"),link=hit.closest("a[href]");
        const range=cursorRange()||savedRange;
        if(cell&&cellSelection&&cellSelection.cells.has(cell)){placeCaret(cellSelection.start);}
        else{
            clearCellSelection();
            if(image||rule){const r=document.createRange();r.selectNode(image||rule);selectRange(r);}
            else if(!range||range.collapsed||!range.intersectsNode(hit)){
                const r=document.caretRangeFromPoint(x,y);
                if(r&&body.contains(r.commonAncestorContainer))selectRange(r);else placeCaret(hit);
            }
        }
        selectedImage=image||null;selectedRule=rule||null;
        contextElement=image||rule||link||hit.closest("span[style],span[class],font")||cell||hit.closest("p,h1,h2,h3,h4,h5,h6,li,blockquote,pre,figure,div,section")||hit;
        const e=contextElement;
        return {path:elementPath(e),tag:e.localName,styleTarget:{path:elementPath(hit),tag:hit.localName},table:!!cell,cells:cellSelection?.cells.size||0,image:!!image,rule:!!rule,link:!!link,list:!!hit.closest("li"),selection:!!range&&!range.collapsed,
            id:e.getAttribute("id")||"",className:e.getAttribute("class")||"",title:e.getAttribute("title")||"",style:e.getAttribute("style")||"",href:link?.getAttribute("href")||""};
    }
    function contextProperties(value){
        const e=contextElement;if(!e||e===body||!body.contains(e))throw new Error("Элемент больше не выбран.");
        const id=String(value.id||"").trim(),existing=id&&document.getElementById(id);
        if(existing&&existing!==e)throw new Error("Идентификатор уже используется.");
        if(id&&/\s/.test(id))throw new Error("Идентификатор не должен содержать пробелы.");
        for(const [key,v] of [["id",id],["class",value.className],["title",value.title],["style",value.style]]){
            if(v)e.setAttribute(key,String(v));else e.removeAttribute(key);
        }
    }
    function contextDelete(){
        const e=contextElement;if(!e||e===body||!body.contains(e)||["table","td","th","tr","thead","tbody","tfoot","html"].includes(e.localName))throw new Error("Для структурных частей таблицы используйте её отдельные команды.");
        const parent=e.parentElement;e.remove();selectedImage=null;selectedRule=null;contextElement=null;placeCaret(parent);
    }
    function contextLink(value){
        const e=contextElement;if(!e||e.localName!=="a"||!body.contains(e))throw new Error("Ссылка не выбрана.");
        if(!value||/^\s*(?:javascript|data):/i.test(value))throw new Error("Недопустимый адрес ссылки.");
        e.setAttribute("href",String(value));
    }
    function insertLink(value){
        const r=cursorRange()||savedRange;if(!r)throw new Error("Установите курсор.");
        const href=String(value.href||"");if(!href||/^\s*(javascript|data):/i.test(href))throw new Error("Недопустимый адрес.");
        const existing=elementAtCaret()?.closest("a[href]");
        if(r.collapsed&&existing){existing.setAttribute("href",href);if(value.text)existing.textContent=value.text;return;}
        if(!r.collapsed&&!value.text){if(!document.execCommand("createLink",false,href))throw new Error("Не удалось создать ссылку.");return;}
        const a=$("a");a.setAttribute("href",href);a.textContent=String(value.text||href);r.deleteContents();r.insertNode(a);r.selectNodeContents(a);selectRange(r);
    }
    function ensureTarget(value){
        let e=body;for(const i of value.path){e=e.children[i];if(!e)throw new Error("Цель ссылки изменилась.");}
        if(e.localName!==value.tag||document.getElementById(value.id))throw new Error("Цель ссылки изменилась.");
        e.id=value.id;
    }
    function installNavigation(text){
        const other=new DOMParser().parseFromString(text,"application/xhtml+xml"),ob=other.body||other.getElementsByTagNameNS(XHTML,"body")[0];
        if(!ob)return false;
        const css=other.getElementById("bf-navigation-defaults"),existing=document.getElementById("bf-navigation-defaults");
        if(css&&!existing)document.head.insertBefore(document.importNode(css,true),document.head.firstChild);
        if(!css&&existing)existing.remove();
        const current=headings(),next=Array.from(ob.querySelectorAll("h1,h2,h3,h4,h5,h6")).filter(h=>h.textContent.trim()||h.querySelector("img"));
        if(current.length!==next.length||current.some((h,i)=>h.localName!==next[i].localName||h.textContent!==next[i].textContent))return false;
        flush();const mark=bookmark(),x=window.scrollX,y=window.scrollY;
        for(const e of Array.from(body.querySelectorAll('[data-bf-navigation="1"]')))e.remove();
        for(let i=0;i<current.length;i++){
            const h=current[i],n=next[i];if(n.id)h.id=n.id;
            const block=n.nextElementSibling;if(block?.getAttribute("data-bf-navigation")==="1")h.after(document.importNode(block,true));
        }
        const root=Array.from(ob.children).find(e=>e.getAttribute("data-bf-navigation")==="1"&&e.id);
        if(root)body.insertBefore(document.importNode(root,true),body.firstChild);
        const navs=Array.from(body.querySelectorAll("nav")),otherNavs=Array.from(ob.querySelectorAll("nav"));
        if(navs.length===otherNavs.length)navs.forEach((n,i)=>{if(otherNavs[i].id)n.id=otherNavs[i].id;});
        // The live selection tracks DOM insertions/removals. Restore scroll, but do not
        // select another element or create a separate automatic-navigation undo step.
        rememberSelection();history[index]=snapshot();++revision;window.scrollTo(x,y);return true;
    }
    const native = new Set(["bold","italic","underline","strikeThrough","subscript","superscript",
        "justifyLeft","justifyCenter","justifyRight","justifyFull","insertOrderedList","insertUnorderedList",
        "indent","outdent","removeFormat","formatBlock","fontName","fontSize","foreColor","hiliteColor",
        "createLink","unlink"]);
    function command(name, value) {
        try {
            if (composing) throw new Error("Завершите ввод текста.");
            cancelViewportRestore();
            if (name === "undo" || name === "redo") { undo(name === "undo" ? -1 : 1); return {ok:true}; }
            restoreSelection();
            flush();
            if (cellSelection && selectedCellsCommand(name,value)) { /* selection-specific formatting */ }
            else if (name === "insertHorizontalRule") {
                clearCellSelection();
                if (!document.execCommand("insertHorizontalRule",false,null))
                    throw new Error("Невозможно вставить разделительную линию.");
            } else if (name === "removeHorizontalRule") {
                const rule=ruleAtCaret();
                if(!rule) throw new Error("Щёлкните по разделительной линии.");
                const parent=rule.parentElement; rule.remove(); selectedRule=null; placeCaret(parent);
            } else if (name.startsWith("table:")) {
                if(cellSelection) { const start=cellSelection.start; clearCellSelection(); placeCaret(start); }
                tableEdit(name.slice(6), value);
            }
            else if(/^justify(Left|Center|Right|Full)$/.test(name)&&cellAtCaret())alignCell(cellAtCaret(),["textAlign",{justifyLeft:"left",justifyCenter:"center",justifyRight:"right",justifyFull:"justify"}[name]]);
            else if(name==="paragraphize"){const count=paragraphsFromSelection();flush();return {ok:true,count,message:"Создано абзацев: "+count};}
            else if(name==="formatBlock")formatBlocks(String(value));
            else if(name==="insertOrderedList")makeList(true);
            else if(name==="insertUnorderedList")makeList(false);
            else if(name==="listMarker")makeList(false,String(value));
            else if(name==="continueNumbering")numberList("continue");
            else if(name==="restartNumbering")numberList("restart");
            else if(name==="nestBullets")nestBullets();
            else if(name==="textCase")textCase(String(value));
            else if(name==="fontSizeCss")cssFontSize(String(value));
            else if(name==="fontName")applyTextProperty("font-family",String(value));
            else if(name==="blockClass")styleClass(false,value);
            else if(name==="localStyle")localStyle(value);
            else if(name==="inlineClass")styleClass(true,value);
            else if(name==="repairParagraphs"){const count=repairParagraphs();flush();return {ok:true,count};}
            else if(name==="insertImage")insertImage(value);
            else if(name==="insertLink")insertLink(value);
            else if(name==="ensureTarget")ensureTarget(value);
            else if(name==="imageProperties")imageEdit(value);
            else if(name==="contextProperties")contextProperties(value);
            else if(name==="contextDelete")contextDelete();
            else if(name==="contextLink")contextLink(value);
            else if (name === "pageColor") body.style.backgroundColor = value;
            else if(name==="paragraphBorder"){
                const blocks=selectedBlocks();if(!blocks.length)throw new Error("Выберите абзац.");
                for(const block of blocks){
                    if(value.style==="none"){block.style.removeProperty("border");block.style.removeProperty("border-radius");}
                    else{block.style.border=value.width+"pt "+value.style+" "+value.color;block.style.borderRadius=value.radius+"pt";block.style.padding=value.padding+"pt";}
                }
            }
            else if (name.startsWith("paragraph")) paragraphStyle(name, value);
            else if (native.has(name)) {
                // Semantic tags for emphasis and scientific indices; CSS for color/font styles.
                document.execCommand("styleWithCSS", false, ["foreColor","hiliteColor","fontName","fontSize"].includes(name));
                if (!document.execCommand(name, false, value ?? null))
                    throw new Error("Эта команда недоступна для текущего выделения.");
            } else throw new Error("Неизвестная команда редактора.");
            rememberSelection();
            flush();
            return {ok:true};
        } catch (error) { return {ok:false, error:String(error.message || error)}; }
    }
    // Insert indentation only between structural blocks. Never alter text nodes
    // in mixed inline content, preformatted text, or xml:space="preserve".
    function formatStructuralWhitespace(root){
        const containers=new Set(["body","section","article","div","table","thead","tbody","tfoot","tr","colgroup","td","th","ul","ol","li","blockquote","figure"]);
        const structural=new Set(["section","article","aside","div","table","thead","tbody","tfoot","tr","td","th","colgroup","col","caption","p","h1","h2","h3","h4","h5","h6","ul","ol","li","blockquote","pre","figure","figcaption","hr"]);
        function visit(e,depth){
            if(e.namespaceURI!==XHTML||e.localName==="pre"||e.getAttributeNS("http://www.w3.org/XML/1998/namespace","space")==="preserve"||/^(pre|pre-wrap|break-spaces)$/.test(e.style?.whiteSpace||""))return;
            for(const child of Array.from(e.children))visit(child,depth+1);
            if(!containers.has(e.localName)||!e.children.length)return;
            const nodes=Array.from(e.childNodes);
            if(nodes.some(n=>n.nodeType===Node.TEXT_NODE?!/^\s*$/.test(n.data):n.nodeType!==Node.ELEMENT_NODE||!structural.has(n.localName)))return;
            for(const n of nodes)if(n.nodeType===Node.TEXT_NODE)n.remove();
            const doc=e.ownerDocument;for(const child of Array.from(e.children))e.insertBefore(doc.createTextNode("\n"+"  ".repeat(depth+1)),child);
            e.appendChild(doc.createTextNode("\n"+"  ".repeat(depth)));
        }
        visit(root,1);
    }
    function formatSource(text){
        try{
            const doc=new DOMParser().parseFromString(String(text),"application/xhtml+xml");
            const root=doc.getElementsByTagNameNS(XHTML,"body")[0];
            if(!root||doc.documentElement.localName!=="html"||doc.querySelector("parsererror"))throw new Error("Некорректный XHTML.");
            compactNamespaces(doc.documentElement);
            formatStructuralWhitespace(root);
            return {ok:true,xml:'<?xml version="1.0" encoding="UTF-8"?>\n'+serializer.serializeToString(doc)};
        }catch(error){return {ok:false,error:String(error.message||error)};}
    }
    function exportDocument() {
        if (composing) return {ok:false, error:"Завершите ввод текста."};
        flush();
        if (history[index].xml === baseline) return {ok:true, changed:false};
        const cloned = document.cloneNode(true);
        const clonedBody = cloned.getElementsByTagNameNS(XHTML, "body")[0];
        const clonedHead = cloned.getElementsByTagNameNS(XHTML, "head")[0];
        // The live style element is always the final head child; remove ONLY that element.
        const injectedIndex = Array.from(document.head.childNodes).indexOf(originalStyle);
        if (injectedIndex >= 0) clonedHead.childNodes[injectedIndex].remove();
        function restoreAttr(name, value) {
            if (value === null) clonedBody.removeAttribute(name);
            else clonedBody.setAttribute(name, value);
        }
        restoreAttr("contenteditable", originalEditable);
        restoreAttr("spellcheck", originalSpell);
        compactNamespaces(cloned.documentElement);
        formatStructuralWhitespace(clonedBody);
        return {ok:true, changed:true, xml:'<?xml version="1.0" encoding="UTF-8"?>\n' +
            serializer.serializeToString(cloned)};
    }
    globalThis.BookForge = {
        command,
        selectedText:()=>String(window.getSelection()||""),
        installNavigation,
        runScript:runLocalScript,
        reviewParagraphs,
        dialog:Object.freeze({message:message=>window.alert(String(message)),confirm:message=>window.confirm(String(message)),
            input:(message,value="")=>window.prompt(String(message),String(value))}),

        capture: exportDocument,
        formatSource,
        accept: () => { flush(); baseline = history[index].xml; },
        setDark: on => { darkPreview=Boolean(on); updateEditorStyle(); return true; },
        jumpTo,
        outline: () => headings().map((h,index)=>({index,level:Number(h.localName[1]),text:h.textContent.trim()})),
        jumpHeading: index => { cancelViewportRestore();clearCellSelection();selectedRule=null;const h=headings()[index]; if(!h) return false; h.scrollIntoView({block:"center"});placeCaret(h);return true; },
        replaceText,
        selectSearch,
        splitLocation,
        prepareContext,
        currentStyleRules,
        elementProperties,
        selectSourceTarget,
        sourceTarget,
        tableWidth:()=>{const table=cellAtCaret()?.closest("table");return table?{width:table.style.width||table.getAttribute("width")||"auto"}:{};},
        bookmark,
        insertionBookmark:()=>{
            const r=cursorRange()||savedRange;if(!r)return {};
            let e=r.endContainer.nodeType===Node.ELEMENT_NODE?r.endContainer:r.endContainer.parentElement;
            if(e===body)return {path:[],tag:"body",offset:0};
            const path=[];for(let n=e;n!==body;n=n.parentElement)path.unshift(Array.from(n.parentElement.children).indexOf(n));
            const prefix=document.createRange();prefix.selectNodeContents(e);prefix.setEnd(r.endContainer,r.endOffset);
            return {path,tag:e.localName,offset:prefix.toString().length};
        },
        restoreInsertionBookmark:mark=>{
            let e=body;for(const index of mark?.path||[]){e=e.children[index];if(!e){placeCaret(body);return;}}
            if(e.localName!==mark?.tag){placeCaret(body);return;}
            const walker=document.createTreeWalker(e,NodeFilter.SHOW_TEXT);let n,left=mark.offset||0;
            while((n=walker.nextNode())){if(left<=n.length){const r=document.createRange();r.setStart(n,left);r.collapse(true);selectRange(r);return;}left-=n.length;}
            const r=document.createRange();r.selectNodeContents(e);r.collapse(false);selectRange(r);
        },
        restoreBookmark,
        takeCopy: () => { const value=pendingCopy; pendingCopy=null; return value; },
        takeLink: () => { const value=pendingLink; pendingLink=""; return value; },
        selectCells: (start,end) => selectCells(start,end),
        state: () => ({
            dirty: timer !== 0 || composing || history[index].xml !== baseline,
            revision,
            link: pendingLink,
            rule: Boolean(ruleAtCaret()),
            image:imageProperties(),
            sourceTarget:pointerSelecting?{}:sourceTarget(),
            styleInfo:styleInfo(),
            navigationSignature:JSON.stringify(headings().map(h=>[h.localName,h.id,h.textContent.trim()])),
            pointerSelecting,
            fontFamily:getComputedStyle(elementAtCaret()||body).fontFamily,
            fontSize:getComputedStyle(elementAtCaret()||body).fontSize,
            selectedCells: cellSelection ? cellSelection.cells.size : 0,
            copy: pendingCopy,
            undo: index > 0 || timer !== 0,
            redo: index + 1 < history.length && timer === 0,
            table: Boolean(cellAtCaret()),
            formats: Object.fromEntries(["bold","italic","underline","strikeThrough","subscript","superscript",
                "justifyLeft","justifyCenter","justifyRight","justifyFull","insertOrderedList","insertUnorderedList"]
                .map(n => [n, document.queryCommandState(n)])),
            block: elementAtCaret()?.closest("p,h1,h2,h3,h4,h5,h6,blockquote,pre")?.localName || document.queryCommandValue("formatBlock")
        })
    };
    return true;
})()
