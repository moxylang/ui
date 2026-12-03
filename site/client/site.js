// The theme switch and the path on the 404 page. Without this script the
// pages still read fine, in the dark theme.

const root = document.documentElement

// 1) theme: dark unless the reader picked light; the choice is remembered
const toggle = document.querySelector("[data-theme-toggle]")
if (toggle) {
  const show = () => {
    const light = root.dataset.theme === "light"
    toggle.textContent = light ? "Dark" : "Light"
    toggle.setAttribute("aria-label", light ? "Switch to the dark theme" : "Switch to the light theme")
  }
  toggle.hidden = false
  show()
  toggle.addEventListener("click", () => {
    const next = root.dataset.theme === "light" ? "dark" : "light"
    root.dataset.theme = next
    try {
      localStorage.setItem("theme", next)
    } catch {}
    show()
  })
}

// 2) the 404 page names the address that was asked for
const asked = document.querySelector("[data-path]")
if (asked) asked.textContent = location.pathname
