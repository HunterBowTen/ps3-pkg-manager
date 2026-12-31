// A language's page is one folder down, so its pictures are in "../img/".
const imageLinks = [...document.querySelectorAll('a[href^="img/"], a[href^="../img/"]')].filter((link) =>
  link.querySelector("img"));

if (imageLinks.length && window.HTMLDialogElement) {
  const closeButton = document.createElement("button");
  closeButton.type = "button";
  closeButton.className = "lightbox-close";
  closeButton.setAttribute("aria-label", "Close image");
  closeButton.textContent = "×";

  const picture = document.createElement("img");

  const lightbox = document.createElement("dialog");
  lightbox.className = "lightbox";
  lightbox.setAttribute("aria-label", "Enlarged image");
  lightbox.append(closeButton, picture);
  document.body.append(lightbox);

  let openedFrom = null;

  imageLinks.forEach((link) => {
    link.setAttribute("aria-haspopup", "dialog");
    link.addEventListener("click", (event) => {
      if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
      event.preventDefault();
      openedFrom = link;
      picture.src = link.href;
      picture.alt = link.querySelector("img").alt;
      document.documentElement.classList.add("lightbox-open");
      lightbox.showModal();
      closeButton.focus();
    });
  });

  closeButton.addEventListener("click", () => lightbox.close());
  lightbox.addEventListener("click", (event) => {
    if (event.target === lightbox) lightbox.close();
  });
  lightbox.addEventListener("keydown", (event) => {
    if (event.key !== "Tab") return;
    event.preventDefault();
    closeButton.focus();
  });
  lightbox.addEventListener("close", () => {
    document.documentElement.classList.remove("lightbox-open");
    openedFrom.focus({ preventScroll: true });
  });
}
