"use strict";

const { tours, posts } = globalThis.JEditorPromo;
const state = { mode: "Tour", locale: "zh-TW", query: "", expandedChapter: 0, tourTime: 0 };
const editions = {
    Tour: { folder: "Tour", captions: "srt", text: "md" },
    Reels: { folder: "Facebook", captions: "zh_TW.srt", text: "txt", ratio: "9:16" },
    Feed: { folder: "Facebook", captions: "zh_TW.srt", text: "txt", ratio: "4:5" }
};
const labels = {
    "zh-TW": {
        Tour: "功能導覽", Reels: "Reels", Feed: "動態消息", locale: "語言", contents: "章節",
        search: "搜尋功能、快捷鍵或時間", clear: "清除搜尋", empty: "找不到相符的段落，請換個關鍵字。",
        count: n => `${n} 段`, play: "播放", toggle: "展開或收合",
        files: "開啟或儲存檔案", save: "按右鍵可將連結另存新檔。",
        video: "影片", cover: "封面", captions: "字幕", guide: "文字版", post: "貼文",
        postLabel: "貼文原文 · 繁體中文", copy: "複製貼文", copied: "已複製貼文",
        manual: "已選取全文，請按 Ctrl+C 或 ⌘C 複製。",
        missing: "無法播放影片。請確認 MP4 與封面在同一個資料夾，或下載影片另行開啟。"
    },
    en: {
        Tour: "Feature tour", Reels: "Reels", Feed: "Feed", locale: "Language", contents: "Chapters",
        search: "Search features, shortcuts or times", clear: "Clear search", empty: "No scenes found. Try another keyword.",
        count: n => n === 1 ? "1 scene" : `${n} scenes`, play: "Play", toggle: "Toggle scenes for",
        files: "Open or save files", save: "Right-click and choose Save link as.",
        video: "Video", cover: "Cover", captions: "Captions", guide: "Guide", post: "Post",
        postLabel: "Original post · Traditional Chinese", copy: "Copy post", copied: "Post copied",
        manual: "Text selected. Press Ctrl+C or ⌘C to copy.",
        missing: "Can't play this video. Check that the MP4 is beside the cover or download it to open in another player."
    },
    "zh-CN": {
        Tour: "功能介绍", Reels: "Reels", Feed: "动态消息", locale: "语言", contents: "章节",
        search: "搜索功能、快捷键或时间", clear: "清除搜索", empty: "找不到匹配的片段，请换个关键词。",
        count: n => `${n} 段`, play: "播放", toggle: "展开或收起",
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
const post = byId("post");
const modeButtons = document.querySelectorAll("button[data-mode]");
const twoDigits = value => String(value).padStart(2, "0");
const normalize = value => value.toLowerCase().replace(/\s/g, "");

function timestamp(seconds) {
    const minute = 60;
    return `${twoDigits(Math.floor(seconds / minute))}:${twoDigits(Math.floor(seconds % minute))}`;
}

function cueAt(cues, time) {
    return cues.findLast(cue => cue.start <= time);
}

function localize() {
    const ui = labels[state.locale];
    const title = state.mode === "Tour" ? ui.Tour : `Facebook ${ui[state.mode]}`;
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
    search.placeholder = ui.search;
    search.setAttribute("aria-label", ui.search);
    document.querySelector(".files").setAttribute("aria-label", ui.files);
    for (const link of document.querySelectorAll(".files a")) link.title = ui.save;
    byId("textFile").firstElementChild.textContent = state.mode === "Tour" ? ui.guide : ui.post;
    byId("copyStatus").textContent = "";
}

function loadEdition(resume) {
    const edition = editions[state.mode];
    const name = state.mode === "Tour" ? state.locale : state.mode;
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
        if (state.mode === "Tour" && state.tourTime) player.currentTime = state.tourTime;
    };
    player.src = video;
    player.load();
    if (resume) play();
}

function selectEdition(mode, locale) {
    const tour = mode === "Tour";
    const sameMode = mode === state.mode;
    const resume = tour && sameMode && !player.paused && !player.ended;
    if (state.mode === "Tour" && !player.onloadedmetadata && !player.error) {
        state.tourTime = player.currentTime;
    }
    state.mode = mode;
    state.locale = locale;
    document.querySelector("main").dataset.edition = mode;
    byId("scene").hidden = byId("guide").hidden = !tour;
    byId("social").hidden = tour;
    localize();
    if (tour) {
        buildChapters();
        filterScenes();
    } else if (!sameMode) {
        post.value = posts[mode];
        post.scrollTop = 0;
        byId("ratio").textContent = editions[mode].ratio;
    }
    if (tour || !sameMode) loadEdition(resume);
}

function play() {
    player.play().catch(error => {
        if (error.name !== "AbortError" && player.error) byId("mediaError").hidden = false;
    });
}

function jump(time) {
    if (!player.onloadedmetadata) player.currentTime = time;
    state.tourTime = time;
    displayScene(true);
    const bounds = player.getBoundingClientRect();
    if (bounds.top < 0 || bounds.bottom > window.innerHeight) {
        player.scrollIntoView({ block: "nearest", behavior: "instant" });
    }
    play();
}

function sceneButton(scene) {
    const button = document.createElement("button");
    button.dataset.time = scene.start;
    button.textContent = scene.title;
    const time = document.createElement("span");
    time.className = "time";
    time.textContent = timestamp(scene.start);
    button.append(time);
    button.onclick = () => jump(scene.start);
    return button;
}

function buildChapters() {
    const tour = tours[state.locale];
    const ui = labels[state.locale];
    chapters.replaceChildren();
    tour.chapters.forEach(({ start, title }, index) => {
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
            state.expandedChapter = state.expandedChapter === start ? null : start;
            expandChapters();
            reveal(heading);
        };
        const end = tour.chapters[index + 1]?.start ?? Infinity;
        for (const scene of tour.scenes) {
            if (scene.start >= start && scene.start < end) list.append(sceneButton(scene));
        }
        chapters.append(section);
    });
}

function expandChapters() {
    for (const section of chapters.children) {
        const start = Number(section.querySelector("[data-chapter]").dataset.chapter);
        const expanded = Boolean(state.query) || state.expandedChapter === start;
        const toggle = section.querySelector(".toggle");
        toggle.hidden = Boolean(state.query);
        toggle.setAttribute("aria-expanded", expanded);
        section.querySelector(".scenes").hidden = !expanded;
    }
}

function filterScenes() {
    const tour = tours[state.locale];
    state.query = normalize(search.value);
    byId("clear").hidden = !search.value;
    let matches = 0;
    let index = 0;
    for (const section of chapters.children) {
        const chapter = section.querySelector("strong").textContent;
        const before = matches;
        for (const row of section.querySelectorAll("[data-time]")) {
            const scene = tour.scenes[index++];
            const terms = [chapter, scene.title, scene.keys, scene.text, timestamp(scene.start)];
            row.hidden = !terms.some(term => normalize(term).includes(state.query));
            if (!row.hidden) matches++;
        }
        section.hidden = before === matches;
    }
    byId("count").textContent = labels[state.locale].count(matches);
    byId("empty").hidden = matches !== 0;
    chapters.scrollTop = 0;
    displayScene(true);
}

function reveal(row) {
    const box = chapters.getBoundingClientRect();
    const item = row.getBoundingClientRect();
    if (item.top < box.top) chapters.scrollTop += item.top - box.top;
    if (item.bottom > box.bottom) chapters.scrollTop += item.bottom - box.bottom;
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

function displayScene(follow) {
    const tour = tours[state.locale];
    const chapter = cueAt(tour.chapters, state.tourTime);
    const scene = cueAt(tour.scenes, state.tourTime);
    const heading = chapters.querySelector(`[data-chapter="${chapter.start}"]`);
    const row = chapters.querySelector(`[data-time="${scene.start}"]`);
    byId("clock").textContent = timestamp(state.tourTime);
    byId("chapterTitle").textContent = `${heading.firstElementChild.textContent} · ${chapter.title}`;
    byId("sceneTitle").textContent = scene.title;
    byId("sceneText").textContent = scene.text;
    byId("keys").textContent = scene.keys;
    chapters.querySelector(".current")?.classList.remove("current");
    heading.classList.add("current");
    chapters.querySelector("[aria-current]")?.removeAttribute("aria-current");
    row.setAttribute("aria-current", "true");
    if (follow && !state.query) state.expandedChapter = chapter.start;
    expandChapters();
    if (follow && !state.query) reveal(row);
}

function syncTime(event) {
    if (state.mode !== "Tour" || player.onloadedmetadata || player.error) return;
    const previous = state.tourTime;
    state.tourTime = player.currentTime;
    const tour = tours[state.locale];
    const seeking = event.type === "seeking";
    if (seeking || cueAt(tour.scenes, previous) !== cueAt(tour.scenes, state.tourTime)) {
        displayScene(seeking || followingPlayback());
    } else if (Math.floor(previous) !== Math.floor(state.tourTime)) {
        byId("clock").textContent = timestamp(state.tourTime);
    }
}

async function copyPost() {
    const text = post.value;
    const status = byId("copyStatus");
    status.textContent = "";
    try {
        await navigator.clipboard.writeText(text);
        if (text === post.value) status.textContent = labels[state.locale].copied;
    } catch {
        if (text !== post.value || state.mode === "Tour") return;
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
search.oninput = filterScenes;
byId("copy").onclick = copyPost;
player.ontimeupdate = player.onseeking = syncTime;
player.onerror = () => { byId("mediaError").hidden = !player.error; };
selectEdition(state.mode, state.locale);
