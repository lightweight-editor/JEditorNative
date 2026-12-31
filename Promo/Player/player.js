"use strict";

const { tours, commands, posts } = globalThis.JEditorPromo;
const state = {
    mode: "Tour", locale: "zh-TW", query: "", scenes: [],
    get guide() { return editions[this.mode].guide; }
};
const guideState = source => ({ source, time: 0, search: "", expandedChapter: 0 });
const verticalPost = { folder: "Facebook", captions: "zh_TW.srt", text: "txt", ratio: "9:16" };
const editions = {
    Tour: { folder: "Tour", captions: "srt", text: "md", guide: guideState(() => tours[state.locale]) },
    Commands: {
        folder: "Commands", name: "Commands-zh-TW", captions: "srt", text: "md",
        guide: guideState(() => commands)
    },
    Reels: verticalPost,
    Feed: { ...verticalPost, ratio: "4:5" },
    Stories: verticalPost
};
const labels = {
    "zh-TW": {
        Tour: "功能導覽", Reels: "Reels", Feed: "動態消息", Stories: "限時動態", locale: "語言", contents: "章節",
        Commands: "指令速查", commandNote: "繁體中文影片 · Windows 開發版預設快捷鍵",
        commandSearch: "搜尋指令、快捷鍵、入口或時間",
        searchHint: "找功能、按鍵或時間", commandHint: "找指令、按鍵、入口或時間",
        search: "搜尋功能、快捷鍵或時間", clear: "清除搜尋", empty: "找不到相符的段落，請換個關鍵字。",
        count: n => `${n} 段`, play: "播放", toggle: "展開或收合",
        prevScene: ["上一段"], nextScene: ["下一段"], replay: ["重播", "重播目前段落"],
        prevResult: ["上個結果"], nextResult: ["下個結果"],
        files: "開啟或儲存檔案", save: "按右鍵可將連結另存新檔。",
        video: "影片", cover: "封面", captions: "字幕", guide: "文字版", post: "貼文",
        postLabel: "貼文原文 · 繁體中文", copy: "複製貼文", copied: "已複製貼文",
        manual: "已選取全文，請按 Ctrl+C 或 ⌘C 複製。",
        missing: "無法播放影片。請確認 MP4 與封面在同一個資料夾，或下載影片另行開啟。"
    },
    en: {
        Tour: "Feature tour", Reels: "Reels", Feed: "Feed", Stories: "Stories", locale: "Language", contents: "Chapters",
        Commands: "Commands", commandNote: "Traditional Chinese video · Windows defaults (dev build)",
        commandSearch: "Search commands, keys, paths or times",
        searchHint: "Feature, key or time", commandHint: "Command, key or time",
        search: "Search features, shortcuts or times", clear: "Clear search", empty: "No scenes found. Try another keyword.",
        count: n => n === 1 ? "1 scene" : `${n} scenes`, play: "Play", toggle: "Toggle scenes for",
        prevScene: ["Previous", "Previous scene"], nextScene: ["Next", "Next scene"],
        prevResult: ["Previous", "Previous result"], nextResult: ["Next", "Next result"],
        replay: ["Replay", "Replay current scene"],
        files: "Open or save files", save: "Right-click and choose Save link as.",
        video: "Video", cover: "Cover", captions: "Captions", guide: "Guide", post: "Post",
        postLabel: "Original post · Traditional Chinese", copy: "Copy post", copied: "Post copied",
        manual: "Text selected. Press Ctrl+C or ⌘C to copy.",
        missing: "Can't play this video. Check that the MP4 is beside the cover or download it to open in another player."
    },
    "zh-CN": {
        Tour: "功能介绍", Reels: "Reels", Feed: "动态消息", Stories: "快拍", locale: "语言", contents: "章节",
        Commands: "指令速查", commandNote: "繁体中文视频 · Windows 开发版默认快捷键",
        commandSearch: "搜索指令、快捷键、入口或时间",
        searchHint: "找功能、按键或时间", commandHint: "找指令、按键、入口或时间",
        search: "搜索功能、快捷键或时间", clear: "清除搜索", empty: "找不到匹配的片段，请换个关键词。",
        count: n => `${n} 段`, play: "播放", toggle: "展开或收起",
        prevScene: ["上一段"], nextScene: ["下一段"], replay: ["重播", "重播当前片段"],
        prevResult: ["上个结果"], nextResult: ["下个结果"],
        files: "打开或保存文件", save: "右键点击可将链接另存为文件。",
        video: "视频", cover: "封面", captions: "字幕", guide: "文字版", post: "帖子",
        postLabel: "帖子原文 · 繁体中文", copy: "复制帖子", copied: "已复制帖子",
        manual: "已选中全文，请按 Ctrl+C 或 ⌘C 复制。",
        missing: "无法播放视频。请确认 MP4 与封面在同一个文件夹，或下载视频后单独打开。"
    }
};

const byId = id => document.getElementById(id);
const player = byId("player");
const search = byId("search");
const chapters = byId("chapters");
const commandList = byId("commandList");
const post = byId("post");
const modeButtons = document.querySelectorAll("button[data-mode]");
const twoDigits = value => String(value).padStart(2, "0");
const normalize = value => value.toLowerCase().replace(/\s/g, "");

function timestamp(seconds) {
    const minute = 60;
    return `${twoDigits(Math.floor(seconds / minute))}:${twoDigits(Math.floor(seconds % minute))}`;
}

function cueAt(cues, time) {
    for (let index = cues.length - 1; index > 0; index--) {
        if (cues[index].start <= time) return cues[index];
    }
    return cues[0];
}

function localize() {
    const ui = labels[state.locale];
    const title = state.guide ? ui[state.mode] : `Facebook ${ui[state.mode]}`;
    const isCommands = state.mode === "Commands";
    document.documentElement.lang = state.locale;
    document.title = `JEditor Native · ${title}`;
    byId("locale").value = state.locale;
    for (const node of document.querySelectorAll("[data-label]")) {
        node.textContent = ui[node.dataset.label];
    }
    for (const button of modeButtons) {
        button.setAttribute("aria-pressed", button.dataset.mode === state.mode);
    }
    player.setAttribute("aria-label", title);
    byId("placement").textContent = title;
    byId("locale").setAttribute("aria-label", ui.locale);
    byId("clear").setAttribute("aria-label", ui.clear);
    search.placeholder = isCommands ? ui.commandHint : ui.searchHint;
    search.setAttribute("aria-label", isCommands ? ui.commandSearch : ui.search);
    chapters.lang = byId("scene").lang = isCommands ? "zh-TW" : state.locale;
    byId("commandNote").lang = byId("sceneSteps").lang = state.locale;
    byId("commandNote").hidden = commandList.hidden = !isCommands;
    if (!isCommands) commandList.replaceChildren();
    byId("keys").hidden = isCommands;
    document.querySelector(".files").setAttribute("aria-label", ui.files);
    for (const link of document.querySelectorAll(".files a")) link.title = ui.save;
    byId("textFile").firstElementChild.textContent = state.guide ? ui.guide : ui.post;
    byId("copyStatus").textContent = "";
}

function loadEdition(resume) {
    const edition = editions[state.mode];
    const name = state.mode === "Tour" ? state.locale : edition.name ?? state.mode;
    const base = `${edition.folder}/JEditor-Native-${name}`;
    const video = `${base}.mp4`;
    byId("videoFile").href = video;
    player.poster = byId("coverFile").href = `${base}.jpg`;
    byId("captionFile").href = `${base}.${edition.captions}`;
    byId("textFile").href = `${base}.${edition.text}`;
    byId("textFile").lastElementChild.textContent = edition.text.toUpperCase();
    byId("mediaError").hidden = true;
    player.onloadedmetadata = () => {
        player.onloadedmetadata = null;
        if (edition.guide?.time) player.currentTime = edition.guide.time;
    };
    player.src = video;
    player.load();
    if (resume) play();
}

function selectInitialEdition() {
    const params = new URLSearchParams(location.search);
    const film = params.get("film");
    const lang = params.get("lang");
    selectEdition(
        Object.hasOwn(editions, film) ? film : state.mode,
        Object.hasOwn(labels, lang) ? lang : state.locale,
        params.get("t")
    );
}

function selectEdition(mode, locale, initialTimestamp) {
    const sameMode = mode === state.mode;
    const resume = sameMode && !player.paused && !player.ended;
    if (state.guide && !player.onloadedmetadata && !player.error) {
        state.guide.time = player.currentTime;
    }
    pendingCopy = null;
    state.mode = mode;
    state.locale = locale;
    document.querySelector("main").dataset.edition = mode;
    byId("scene").hidden = byId("guide").hidden = !state.guide;
    byId("social").hidden = Boolean(state.guide);
    localize();
    if (state.guide) {
        search.value = state.guide.search;
        buildChapters();
        const initialScene = initialTimestamp
            && state.scenes.find(scene => timestamp(scene.start) === initialTimestamp);
        if (initialScene) state.guide.time = initialScene.start;
        filterScenes(Boolean(initialScene));
    } else if (!sameMode) {
        post.value = posts[mode];
        post.scrollTop = 0;
        byId("ratio").textContent = editions[mode].ratio;
    }
    if (!sameMode || mode === "Tour") loadEdition(resume);
}

function play() {
    player.play().catch(error => {
        if (error.name !== "AbortError" && player.error) byId("mediaError").hidden = false;
    });
}

function jump(time, startPlayback = true) {
    if (!startPlayback) player.pause();
    if (!player.onloadedmetadata) player.currentTime = time;
    state.guide.time = time;
    displayScene(true);
    const bounds = player.getBoundingClientRect();
    if (bounds.top < 0 || bounds.bottom > window.innerHeight) {
        player.scrollIntoView({ block: "nearest", behavior: "instant" });
    }
    if (startPlayback) play();
}

const commandName = { "zh-TW": "tw", en: "en", "zh-CN": "cn" };

function indexCommand(entry) {
    const terms = Object.entries(entry).map(([key, value]) => ({
        text: normalize(value),
        lang: Object.keys(commandName).find(lang => commandName[lang] === key) ?? state.locale
    }));
    return { ...entry, terms };
}

function sceneButton(scene, chapter) {
    const button = document.createElement("button");
    button.dataset.time = scene.start;
    const label = document.createElement("span");
    label.textContent = scene.title;
    const detail = document.createElement("span");
    detail.className = "detail";
    label.append(detail);
    const time = document.createElement("span");
    time.className = "time";
    time.textContent = timestamp(scene.start);
    button.append(label, time);
    button.onclick = () => jump(scene.start);
    const terms = [chapter, scene.title, scene.keys ?? "", scene.text, time.textContent].map(normalize);
    state.scenes.push({ ...scene, terms, entries: scene.entries?.map(indexCommand), button, detail });
    return button;
}

function buildChapters() {
    const guide = state.guide;
    const timeline = guide.source();
    const ui = labels[state.locale];
    state.scenes = [];
    chapters.replaceChildren();
    timeline.chapters.forEach(({ start, title }, index) => {
        const section = byId("chapter").content.firstElementChild.cloneNode(true);
        const heading = section.querySelector("[data-chapter]");
        const toggle = section.querySelector(".toggle");
        const list = section.querySelector(".scenes");
        heading.dataset.chapter = start;
        heading.querySelector(".number").textContent = twoDigits(index + 1);
        heading.querySelector("strong").textContent = title;
        heading.querySelector(".time").textContent = timestamp(start);
        heading.title = `${ui.play} · ${title}`;
        heading.onclick = () => jump(start);
        list.id = `scenes-${start}`;
        toggle.setAttribute("aria-controls", list.id);
        toggle.setAttribute("aria-label", `${ui.toggle} ${title}`);
        toggle.onclick = () => {
            guide.expandedChapter = guide.expandedChapter === start ? null : start;
            expandChapters();
            reveal(heading);
        };
        const end = timeline.chapters[index + 1]?.start ?? Infinity;
        for (const scene of timeline.scenes) {
            if (scene.start >= start && scene.start < end) list.append(sceneButton(scene, title));
        }
        chapters.append(section);
    });
}

function expandChapters() {
    for (const section of chapters.children) {
        const start = Number(section.querySelector("[data-chapter]").dataset.chapter);
        const expanded = Boolean(state.query) || state.guide.expandedChapter === start;
        const toggle = section.querySelector(".toggle");
        toggle.hidden = Boolean(state.query);
        toggle.setAttribute("aria-expanded", expanded);
        section.querySelector(".scenes").hidden = !expanded;
    }
}

function matchCommands(scene) {
    const { entries, detail } = scene;
    for (const entry of entries) {
        entry.match = state.query && entry.terms.find(term => term.text.includes(state.query));
    }
    const hit = entries.find(entry => entry.match);
    if (!hit) {
        detail.textContent = "";
        return false;
    }
    detail.lang = hit.match.lang;
    detail.textContent = `${hit[commandName[hit.match.lang]]} · ${hit.keys}`;
    return true;
}

function filterScenes(follow = true) {
    state.guide.search = search.value;
    state.query = normalize(search.value);
    byId("clear").hidden = !search.value;
    let matches = 0;
    for (const scene of state.scenes) {
        const match = scene.entries && matchCommands(scene);
        scene.button.hidden = !match && !scene.terms.some(term => term.includes(state.query));
        if (!scene.button.hidden) matches++;
    }
    for (const section of chapters.children) {
        section.hidden = !section.querySelector("[data-time]:not([hidden])");
    }
    byId("count").textContent = labels[state.locale].count(matches);
    byId("empty").hidden = matches !== 0;
    chapters.scrollTop = 0;
    displayScene(follow);
    if (!follow && !state.query) {
        const row = chapters.querySelector(".scenes:not([hidden]) [aria-current]")
            ?? chapters.querySelector(".toggle[aria-expanded=true]");
        if (row) reveal(row);
    }
}

function reveal(row) {
    const box = chapters.getBoundingClientRect();
    const item = row.getBoundingClientRect();
    if (item.top < box.top) chapters.scrollTop -= Math.ceil(box.top - item.top);
    if (item.bottom > box.bottom) chapters.scrollTop += Math.ceil(item.bottom - box.bottom);
}

function followingPlayback() {
    if (state.query || search === document.activeElement) return false;
    const active = chapters.querySelector("[aria-current]");
    const focused = chapters.querySelector(":focus-visible");
    if (focused && focused !== active) return false;
    const box = chapters.getBoundingClientRect();
    const item = active.getBoundingClientRect();
    return item.bottom > box.top && item.top < box.bottom && item.height > 0;
}

function displayCommands(entries) {
    commandList.replaceChildren();
    for (const entry of entries) {
        const row = document.createElement("li");
        row.dataset.command = entry.tw;
        if (entry.match) row.className = "match";
        const label = document.createElement("div");
        const title = document.createElement("strong");
        title.textContent = entry.tw;
        label.append(title);
        const translation = entry[commandName[state.locale]];
        if (translation !== entry.tw) {
            const name = document.createElement("span");
            name.lang = state.locale;
            name.textContent = translation;
            label.append(" · ", name);
        }
        const path = document.createElement("span");
        path.className = "path";
        path.textContent = entry.path;
        label.append(path);
        const keys = document.createElement("kbd");
        keys.textContent = entry.keys;
        row.append(label, keys);
        commandList.append(row);
    }
    const hit = commandList.querySelector(".match");
    commandList.scrollTop = hit?.offsetTop ?? 0;
}

function displaySteps(scene) {
    const ui = labels[state.locale];
    const previous = state.scenes.findLast(row => row.start < scene.start && !row.button.hidden);
    const next = state.scenes.find(row => row.start > scene.start && !row.button.hidden);

    function bind(id, target, [text, title = text]) {
        const button = byId(id);
        button.querySelector("span").textContent = text;
        button.title = title;
        button.setAttribute("aria-label", title);
        button.disabled = !target;
        button.onclick = target ? () => {
            const replay = target === scene;
            jump(target.start, replay || (!player.paused && !player.ended));
            if (state.query && !replay) reveal(target.button);
        } : null;
    }

    bind("prevScene", previous, state.query ? ui.prevResult : ui.prevScene);
    bind("replayScene", scene, ui.replay);
    bind("nextScene", next, state.query ? ui.nextResult : ui.nextScene);
}

function displayScene(follow) {
    const { time, source } = state.guide;
    const chapter = cueAt(source().chapters, time);
    const scene = cueAt(state.scenes, time);
    const heading = chapters.querySelector(`[data-chapter="${chapter.start}"]`);
    byId("clock").textContent = timestamp(time);
    byId("chapterTitle").textContent = `${heading.firstElementChild.textContent} · ${chapter.title}`;
    byId("sceneTitle").textContent = scene.title;
    byId("sceneText").textContent = scene.text;
    byId("keys").textContent = scene.keys ?? "";
    if (scene.entries) displayCommands(scene.entries);
    chapters.querySelector(".current")?.classList.remove("current");
    heading.classList.add("current");
    chapters.querySelector("[aria-current]")?.removeAttribute("aria-current");
    scene.button.setAttribute("aria-current", "true");
    if (follow && !state.query) state.guide.expandedChapter = chapter.start;
    expandChapters();
    displaySteps(scene);
    if (follow && !state.query) reveal(scene.button);
}

function syncTime(event) {
    const guide = state.guide;
    if (!guide || player.onloadedmetadata || player.error) return;
    const previous = guide.time;
    guide.time = player.currentTime;
    if (Math.floor(previous) === Math.floor(guide.time)) return;
    if (cueAt(state.scenes, previous) !== cueAt(state.scenes, guide.time)) {
        displayScene(event.type === "seeking" || followingPlayback());
    } else {
        byId("clock").textContent = timestamp(guide.time);
    }
}

let pendingCopy;

async function copyPost() {
    const request = Symbol();
    pendingCopy = request;
    const status = byId("copyStatus");
    status.textContent = "";
    try {
        await navigator.clipboard.writeText(post.value);
        if (pendingCopy === request) status.textContent = labels[state.locale].copied;
    } catch {
        if (pendingCopy !== request) return;
        post.focus();
        post.select();
        status.textContent = labels[state.locale].manual;
    }
}

for (const button of modeButtons) {
    button.onclick = () => {
        if (state.mode !== button.dataset.mode) selectEdition(button.dataset.mode, state.locale);
    };
}
byId("locale").onchange = event => selectEdition(state.mode, event.target.value);
byId("clear").onclick = () => {
    search.value = "";
    filterScenes();
    search.focus();
};
search.oninput = () => filterScenes();
byId("copy").onclick = copyPost;
player.ontimeupdate = player.onseeking = syncTime;
player.onerror = () => { byId("mediaError").hidden = !player.error; };
selectInitialEdition();
