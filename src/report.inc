
static const wchar_t kReportUrl[] = L"https://www.microsoft.com/en-us/wdsi/filesubmission";

static std::wstring ReportText() {
    return L"Sub Umbra Browser " UMBRA_VERSION_WSTR L" (Umbra.exe) by Studio Black: a free, open-source (GPL-3.0) web browser "
           L"for Windows built on Chromium. Source code and releases: "
           L"https://github.com/YoItSoul/Sub-Umbra-Browser . Release builds are made from the public source "
           L"by GitHub Actions. We believe this detection is a false positive and ask that it be reviewed.";
}

static void WdsiFill(Tab* t) {
    if (!t || !t->wdsiHelp || !t->wv) return;
    std::wstring u = Lower(t->url);
    if (!StartsWith(u, L"https://www.microsoft.com/") || u.find(L"/wdsi/filesubmission") == std::wstring::npos) return;
    std::wstring js = LR"JS((() => {
  if (window.__umbraFill) return; window.__umbraFill = 1;
  const text = TEXT;
  const want = /additional information|description|comment|details|why do you/i;
  const labelOf = el => {
    let s = (el.getAttribute("aria-label") || "") + " " + (el.placeholder || "");
    if (el.id) { const l = document.querySelector(`label[for="${CSS.escape(el.id)}"]`); if (l) s += " " + l.textContent; }
    const by = el.getAttribute("aria-labelledby");
    if (by) for (const id of by.split(/\s+/)) { const l = document.getElementById(id); if (l) s += " " + l.textContent; }
    const c = el.closest("label"); if (c) s += " " + c.textContent;
    return s;
  };
  const fill = (el, v = text) => {
    const proto = el.tagName === "TEXTAREA" ? HTMLTextAreaElement.prototype : HTMLInputElement.prototype;
    Object.getOwnPropertyDescriptor(proto, "value").set.call(el, v);
    el.dispatchEvent(new Event("input", { bubbles: true }));
    el.dispatchEvent(new Event("change", { bubbles: true }));
  };
  const pass = () => {
    for (const el of document.querySelectorAll("textarea")) {
      if (el.value || el.dataset.umbraFilled) continue;
      if (want.test(labelOf(el))) { fill(el); el.dataset.umbraFilled = "1"; }
    }
    const clean = document.getElementById("userOpinionClean");
    if (clean && !clean.dataset.umbraFilled && clean.offsetParent !== null) { clean.click(); clean.dataset.umbraFilled = "1"; }
    const sig = document.getElementById("signatureVersion");
    if (sig && SIGVER && !sig.value && !sig.dataset.umbraFilled) { fill(sig, SIGVER); sig.dataset.umbraFilled = "1"; }
  };
  pass();
  const mo = new MutationObserver(pass);
  mo.observe(document.documentElement, { subtree: true, childList: true, attributes: true, attributeFilter: ["class", "style", "hidden"] });
  setTimeout(() => mo.disconnect(), 15 * 60 * 1000);
})();)JS";
    size_t p = js.find(L"TEXT");
    js.replace(p, 4, JVal::S(ReportText()).dump());
    wchar_t ver[64] = L""; DWORD n = sizeof ver;
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows Defender\\Signature Updates", L"AVSignatureVersion", RRF_RT_REG_SZ, nullptr, ver, &n);
    for (size_t q; (q = js.find(L"SIGVER")) != std::wstring::npos;) js.replace(q, 6, JVal::S(ver).dump());
    t->wv->ExecuteScript(js.c_str(), nullptr);
}

static void ShowSelfInExplorer() {
    std::wstring exe = SelfExe();
    if (PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(exe.c_str())) {
        SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
        ILFree(pidl);
    }
}

static void ReportMessage(const std::wstring& type) {
    if (type == L"showSelf") { ShowSelfInExplorer(); return; }
    int id = CreateTab(kReportUrl, true, -1, false);
    if (Tab* t = FindTab(id)) t->wdsiHelp = true;
    JVal m = JVal::O();
    m.set(L"type", JVal::S(L"wdsiHelp"));
    m.set(L"tab", JVal::N(id));
    m.set(L"info", JVal::S(ReportText()));
    Send(m);
}
