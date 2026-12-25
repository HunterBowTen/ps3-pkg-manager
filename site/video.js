document.querySelectorAll("a.video[data-embed]").forEach((link) => {
  link.addEventListener("click", (event) => {
    if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
    event.preventDefault();
    const player = document.createElement("iframe");
    player.title = link.dataset.title;
    player.allow = "autoplay; encrypted-media; fullscreen; picture-in-picture";
    player.allowFullscreen = true;
    player.referrerPolicy = "strict-origin-when-cross-origin";
    player.src = `${link.dataset.embed}?autoplay=1&rel=0`;
    const frame = document.createElement("div");
    frame.className = "video";
    frame.append(player);
    link.replaceWith(frame);
    player.focus();
  });
});
