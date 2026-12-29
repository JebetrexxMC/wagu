/* 5.03.01: "Report a problem" = a form (title, description, reason) mailed to the MP contact email.
   No GitHub link: the reports never point to the source repo. Sent with FormSubmit (no server of our own);
   if that fails, the phone's / PC's mail app opens with the same text. */
(function(){
  var to = ["senjimacase", "gmail.com"].join("@");
  var dlg = document.getElementById("Report"), form = document.getElementById("ReportForm");
  if(!dlg || !form) return;
  var st = document.getElementById("ReportStatus"), btn = form.querySelector("button[type=submit]");
  document.querySelectorAll("[data-report]").forEach(function(a){
    a.addEventListener("click", function(e){ e.preventDefault(); st.textContent = ""; st.className = "rp-status";
      if(dlg.showModal) dlg.showModal(); else dlg.setAttribute("open", ""); form.rtitle.focus(); });
  });
  dlg.querySelectorAll("[data-close]").forEach(function(b){ b.addEventListener("click", function(){ dlg.close ? dlg.close() : dlg.removeAttribute("open"); }); });
  form.addEventListener("submit", function(e){
    e.preventDefault();
    var f = form, d = {
      title: f.rtitle.value.trim(), reason: f.reason.value, description: f.description.value.trim(),
      contact: f.contact.value.trim(), page: location.href, agent: navigator.userAgent
    };
    if(!d.title || !d.reason || d.description.length < 10){ st.textContent = "Fill in the title, the reason and a description (10+ characters)."; st.className = "rp-status bad"; return; }
    if(f._honey.value) return;   // bots
    btn.disabled = true; st.textContent = "Sending..."; st.className = "rp-status";
    var subject = "[MP report] " + d.reason + ": " + d.title;
    fetch("https://formsubmit.co/ajax/" + to, {
      method: "POST", headers: {"Content-Type": "application/json", "Accept": "application/json"},
      body: JSON.stringify({_subject: subject, _template: "table", _captcha: "false",
        Title: d.title, Reason: d.reason, Description: d.description, "Reply to": d.contact || "-", Page: d.page, Device: d.agent})
    }).then(function(r){ return r.json().catch(function(){ return {}; }).then(function(j){ if(!r.ok || String(j.success) === "false") throw new Error(j.message || r.status); }); })
      .then(function(){ st.textContent = "Thanks - your report was sent."; st.className = "rp-status ok"; f.reset(); })
      .catch(function(){
        st.innerHTML = "Could not send it from the page. Your mail app opens instead - just tap Send.";
        st.className = "rp-status bad";
        location.href = "mailto:" + to + "?subject=" + encodeURIComponent(subject) + "&body=" + encodeURIComponent(
          "Title: " + d.title + "\nReason: " + d.reason + "\nReply to: " + (d.contact || "-") + "\n\n" + d.description + "\n\nPage: " + d.page);
      })
      .finally(function(){ btn.disabled = false; });
  });
})();
