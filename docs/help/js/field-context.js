// Contextual reference for custom fields not present in the shared property catalog.
// Treat URL data as text, never as HTML or executable content. No fetch/file reads.
(() => {
  const container = document.getElementById("field-context");
  const encoded = new URLSearchParams(location.search).get("context");
  if (!container || !encoded) return;
  let field;
  try { field = JSON.parse(encoded); } catch { return; }
  if (typeof field.label !== "string" || typeof field.id !== "string") return;
  container.replaceChildren();
  const add = (tag, text) => {
    const element = document.createElement(tag);
    element.textContent = text;
    container.append(element);
    return element;
  };
  const heading = add("h2", field.label);
  heading.id = field.id;
  document.title = `${field.label} - Vecto Help`;
  add("p", `Field: ${field.id}`);
  if (typeof field.type === "string") add("p", `Value type: ${field.type}`);
  if (typeof field.description === "string" && field.description)
    add("p", field.description);
  if (Array.isArray(field.choices) && field.choices.length) {
    add("h3", "Available choices");
    const list = add("ul", "");
    for (const choice of field.choices) {
      const item = document.createElement("li");
      item.textContent = String(choice);
      list.append(item);
    }
  }
  heading.scrollIntoView();
})();
