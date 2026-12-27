const slides = [
  ["screen0", "软件管家 · USB 传输", "Apps · USB transfer"],
  ["screen1", "游戏管家 · 存档快照", "Games · Save snapshots"],
  ["screen2", "性能助手 · 温度趋势", "Performance · Trends"],
  ["player", "影音中心 · 音乐播放", "Media · Music"],
  ["screen3", "影音中心 · 媒体库", "Media · Library"],
  ["bili", "影音中心 · B 站", "Media · Bilibili"],
  ["screen4", "看球 · 直播频道", "Matchday · Channels"],
  ["fixtures", "看球 · 比赛赛程", "Matchday · Fixtures"],
];
const gallery = document.querySelector(".gallery");
const dialog = document.querySelector("#zoom");
const lang = document.querySelector("#language");
const copy = document.querySelectorAll("[data-en]");
const dots = document.querySelector(".progress");
let frame = 0;
let english = false;
copy.forEach((el) => {
  el.dataset.zh = el.textContent;
});
slides.forEach(() => dots.append(document.createElement("i")));

function show(index) {
  frame = (index + slides.length) % slides.length;
  const slide = slides[frame];
  const title = slide[english ? 2 : 1];
  document.querySelectorAll(".screen, #zoom img").forEach((image) => {
    image.alt = title;
    image.src = "images/" + slide[0] + ".png";
  });
  document.querySelector("#caption").textContent = title;
  document.querySelector("#large-caption").textContent = title;
  Array.from(dots.children).forEach((dot, n) => dot.classList.toggle("active", n === frame));
}

function language(useEnglish) {
  english = useEnglish;
  document.documentElement.lang = english ? "en" : "zh-CN";
  document.title = english
    ? "Harbor NX · Five homebrew apps for Switch"
    : "海湾 Harbor NX · 五款 Switch 自制应用";
  copy.forEach((el) => {
    el.textContent = english ? el.dataset.en : el.dataset.zh;
  });
  lang.querySelector("span").textContent = english ? "中文" : "EN";
  lang.setAttribute("aria-label", english ? "切换为中文" : "English");
  for (const [selector, zh, en] of [
    ["nav", "导航", "Navigation"],
    [".gallery", "应用界面预览", "Screen previews"],
    [".prev", "上一张", "Previous"],
    [".next", "下一张", "Next"],
    [".device", "放大示例界面", "Enlarge sample screen"],
    ["#close", "关闭", "Close"],
  ]) {
    document
      .querySelectorAll(selector)
      .forEach((el) => el.setAttribute("aria-label", english ? en : zh));
  }
  show(frame);
}

lang.addEventListener("click", () => {
  language(!english);
  const url = new URL(location.href);
  if (english) url.searchParams.set("lang", "en");
  else url.searchParams.delete("lang");
  if (location.protocol !== "file:") history.replaceState(null, "", url);
});
document.querySelectorAll(".next").forEach((button) => (button.onclick = () => show(frame + 1)));
document.querySelectorAll(".prev").forEach((button) => (button.onclick = () => show(frame - 1)));
document.querySelectorAll(".device, [data-shot]").forEach((button) => {
  button.onclick = () => {
    if (button.hasAttribute("data-shot")) show(Number(button.dataset.shot));
    dialog.showModal();
  };
});
document.querySelector("#close").onclick = () => dialog.close();
dialog.addEventListener("click", (event) => {
  if (event.target === dialog) dialog.close();
});
for (const region of [gallery, dialog]) {
  region.addEventListener("keydown", (event) => {
    if (event.key === "ArrowRight") show(frame + 1);
    if (event.key === "ArrowLeft") show(frame - 1);
  });
}
language(new URLSearchParams(location.search).get("lang") === "en");
