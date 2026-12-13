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
        if (!mark || !mark[0] || !mark[2]) { placeCaret(body); return; }
        const find = path => path.reduce((n, i) => n && n.childNodes[i], body);
        const a = find(mark[0]), b = find(mark[2]);
        if (!a || !b) { placeCaret(body); return; }
        const bound = n => n.nodeType === Node.TEXT_NODE ? n.length : n.childNodes.length;
        const range = document.createRange();
        range.setStart(a, Math.min(mark[1], bound(a)));
        range.setEnd(b, Math.min(mark[3], bound(b)));
        window.getSelection().removeAllRanges();
        window.getSelection().addRange(range);
        savedRange = range.cloneRange();
    }
    function snapshot() {
        return { xml: serializer.serializeToString(body), mark: bookmark(), scroll: window.scrollY };
    }
    // Unified undo for native typing and DOM-based table editing. Bound memory and coalesce typing.
    let history = [snapshot()], index = 0, lastType = 0, timer = 0, revision = 0;
    let baseline = history[0].xml;
    function checkpoint(typing = false) {
        clearTimeout(timer);
        timer = 0;
        const next = snapshot();
        if (next.xml === history[index].xml) {
            history[index].mark = next.mark;
            history[index].scroll = next.scroll;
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
    function flush() { checkpoint(false); lastType = 0; }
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
        restoreBookmark(entry.mark);
        window.scrollTo(0, entry.scroll);
    }
    function undo(delta) {
        flush();
        const next = index + delta;
        if (next >= 0 && next < history.length) {
            index = next;
            ++revision;
            clearCellSelection();
            selectedRule = null;
            applyHistory(history[index]);
        }
    }
    body.addEventListener("beforeinput", e => {
        if (e.inputType === "historyUndo" || e.inputType === "historyRedo") {
            e.preventDefault();
            undo(e.inputType === "historyUndo" ? -1 : 1);
        } else if (!timer && !(lastType && Date.now() - lastType < 750)) {
            // Keep the pre-edit caret in the previous history entry.
            history[index].mark = bookmark();
        }
    });
    let composing = false;
    body.addEventListener("compositionstart", () => { composing = true; });
    body.addEventListener("compositionend", () => { composing = false; checkpoint(true); });
    body.addEventListener("input", () => {
        if (!composing) {
            clearTimeout(timer);
            timer = setTimeout(() => checkpoint(true), 200);
        }
    });
    document.addEventListener("keydown", e => {
        if (!(e.ctrlKey || e.metaKey) || e.altKey) return;
        const k = e.key.toLowerCase();
        if (k === "z" || k === "y") {
            e.preventDefault();
            undo(k === "y" || e.shiftKey ? 1 : -1);
        }
    });
    // Links are resolved here, but native code decides whether an EPUB target is safe
    // and loads it only after capturing current edits. No external navigation.
    let pendingLink = "", selectedRule = null, suppressLinkClick = false;
    document.addEventListener("click", e => {
        const element = e.target.closest && e.target.closest("a[href], area[href], hr, button, input, select, textarea");
        if (!element) return;
        e.preventDefault();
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
        clearCellSelection(); selectedRule=null;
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
        if(!cellSelection){document.execCommand("insertText",false,text);return;}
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
    let cellSelection = null, dragCell = null, pendingCopy = null;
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
        selectedRule = null; suppressLinkClick = false;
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
        dragCell = null;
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
    function selectedCellsCommand(name,value) {
        const selected=cellSelection;
        const cellStyles={"table:cellColor":"backgroundColor","table:cellAlign":"verticalAlign",
            "table:cellPadding":"padding","table:cellBorder":"borderWidth"};
        if(cellStyles[name]) {
            for(const c of selected.cells) {
                c.style[cellStyles[name]]=(name==="table:cellPadding"||name==="table:cellBorder")?value+"px":value;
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
    function tableEdit(action, value) {
        if (action === "insert") { insertTable(value); return; }
        const cell = cellAtCaret();
        if (!cell) throw new Error("Установите курсор в ячейку таблицы.");
        const table = cell.closest("table");
        if (action === "delete") {
            const p = $("p"); p.appendChild($("br"));
            table.replaceWith(p); placeCaret(p); return;
        }
        if (action === "cellColor") { cell.style.backgroundColor = value; return; }
        if (action === "cellAlign") { cell.style.verticalAlign = value; return; }
        if (action === "cellPadding") { cell.style.padding = value + "px"; return; }
        if (action === "cellBorder") { cell.style.borderWidth = value + "px"; cell.style.borderStyle = value ? "solid" : "none"; return; }
        if (action === "tableWidth") { table.style.width = value + "%"; return; }
        if (action === "header") {
            const next = $(cell.localName === "td" ? "th" : "td");
            for (const a of Array.from(cell.attributes))
                next.setAttributeNS(a.namespaceURI, a.name, a.value);
            if (next.localName === "td") next.removeAttribute("scope");
            next.append(...Array.from(cell.childNodes));
            cell.replaceWith(next); placeCaret(next); return;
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

    function headings() {
        return Array.from(body.querySelectorAll("h1,h2,h3,h4,h5,h6"));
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
    const native = new Set(["bold","italic","underline","strikeThrough","subscript","superscript",
        "justifyLeft","justifyCenter","justifyRight","justifyFull","insertOrderedList","insertUnorderedList",
        "indent","outdent","removeFormat","formatBlock","fontName","fontSize","foreColor","hiliteColor",
        "createLink","unlink"]);
    function command(name, value) {
        try {
            if (composing) throw new Error("Завершите ввод текста.");
            restoreSelection();
            if (name === "undo" || name === "redo") { undo(name === "undo" ? -1 : 1); return {ok:true}; }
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
            else if (name === "pageColor") body.style.backgroundColor = value;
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
        return {ok:true, changed:true, xml:'<?xml version="1.0" encoding="UTF-8"?>\n' +
            serializer.serializeToString(cloned)};
    }
    globalThis.BookForge = {
        command,
        capture: exportDocument,
        accept: () => { flush(); baseline = history[index].xml; },
        setDark: on => { darkPreview=Boolean(on); updateEditorStyle(); return true; },
        jumpTo,
        outline: () => headings().map((h,index)=>({index,level:Number(h.localName[1]),text:h.textContent.trim()})),
        jumpHeading: index => { clearCellSelection();selectedRule=null;const h=headings()[index]; if(!h) return false; h.scrollIntoView({block:"center"});placeCaret(h);return true; },
        replaceText,
        selectSearch,
        takeCopy: () => { const value=pendingCopy; pendingCopy=null; return value; },
        takeLink: () => { const value=pendingLink; pendingLink=""; return value; },
        selectCells: (start,end) => selectCells(start,end),
        state: () => ({
            dirty: timer !== 0 || composing || history[index].xml !== baseline,
            revision,
            link: pendingLink,
            rule: Boolean(ruleAtCaret()),
            selectedCells: cellSelection ? cellSelection.cells.size : 0,
            copy: pendingCopy,
            undo: index > 0 || timer !== 0,
            redo: index + 1 < history.length && timer === 0,
            table: Boolean(cellAtCaret()),
            formats: Object.fromEntries(["bold","italic","underline","strikeThrough","subscript","superscript",
                "justifyLeft","justifyCenter","justifyRight","justifyFull","insertOrderedList","insertUnorderedList"]
                .map(n => [n, document.queryCommandState(n)])),
            block: document.queryCommandValue("formatBlock")
        })
    };
    return true;
})()
