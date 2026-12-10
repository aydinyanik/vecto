/* Use local script assets: file:// cannot fetch JSON or start file-based workers. */
(() => {
  const input = document.getElementById("mkdocs-search-query");
  const results = document.getElementById("mkdocs-search-results");
  if (!input || !results) return;

  function load(name) {
    return new Promise((resolve, reject) => {
      const script = document.createElement("script");
      script.src = base_url + "/search/" + name;
      script.onload = resolve;
      script.onerror = reject;
      document.head.appendChild(script);
    });
  }

  Promise.all([load("lunr.js"), load("offline-index.js")]).then(() => {
    const documents = new Map(window.vectoSdkSearch.map(doc => [doc.location, doc]));
    const index = lunr(function () {
      this.ref("location");
      this.field("title", { boost: 10 });
      this.field("text");
      for (const doc of documents.values()) this.add(doc);
    });
    function search() {
      results.replaceChildren();
      const terms = input.value.trim().toLowerCase().split(/\s+/).filter(Boolean);
      if (!terms.length) return;
      const matches = index.query(query => {
        for (const term of terms) query.term(term);
      });
      for (const match of matches.slice(0, 100)) {
        const doc = documents.get(match.ref);
        const article = document.createElement("article");
        const heading = document.createElement("h3");
        const link = document.createElement("a");
        link.href = base_url + "/" + doc.location;
        link.textContent = doc.title;
        heading.appendChild(link);
        const summary = document.createElement("p");
        summary.textContent = doc.text.slice(0, 200);
        article.append(heading, summary);
        results.appendChild(article);
      }
      if (!matches.length) results.textContent = "No results found";
    }
    input.value = new URLSearchParams(location.search).get("q") || "";
    input.addEventListener("input", search);
    search();
  }).catch(() => {
    results.textContent = "Search could not load. Browse the class reference using the sidebar.";
  });
})();
