// Static links still work without JavaScript or when GitHub's API is unavailable.
(async () => {
  const repository = "cpstest-tech/SplatQuest";
  const releases = "https://github.com/" + repository + "/releases";
  const version = document.querySelector("#latest-release");
  const cards = [...document.querySelectorAll(".package[data-platform]")];
  const packages = {
    windows: /^(?:SplatQuest|SplatPC)-Builder-Windows-x64\.zip$/i,
    macos: /^(?:SplatQuest|SplatPC)-Builder-macOS\.dmg$/i,
    linux: /^(?:SplatQuest|SplatPC)-Builder-x86_64\.AppImage$/i,
  };
  if (!version || cards.length !== 3 || !cards.every((card) => packages[card.dataset.platform])) return;

  try {
    const response = await fetch("https://api.github.com/repos/" + repository + "/releases?per_page=20", {
      credentials: "omit",
      cache: "no-cache",
    });
    if (!response.ok) return;
    const entries = await response.json();
    if (!Array.isArray(entries)) return;
    const published = entries
      .filter((entry) => entry && !entry.draft && entry.published_at &&
        typeof entry.tag_name === "string" && entry.tag_name &&
        Array.isArray(entry.assets))
      .sort((a, b) => Date.parse(b.published_at) - Date.parse(a.published_at));

    for (const entry of published) {
      const builds = cards.map(({dataset}) => entry.assets.find((asset) =>
        asset && asset.state === "uploaded" && packages[dataset.platform].test(asset.name)));
      // Keep all three installers on the same release; ignore incomplete uploads.
      if (builds.some((asset) => !asset)) continue;
      const tag = encodeURIComponent(entry.tag_name);
      cards.forEach((card, index) => {
        card.href = releases + "/download/" + tag + "/" + encodeURIComponent(builds[index].name);
      });
      version.href = releases + "/tag/" + tag;
      version.textContent = version.dataset.label + ": " + entry.tag_name +
        (entry.prerelease ? " · " + version.dataset.preview : "");
      break;
    }
  } catch {
    // Keep the native GitHub download links if the request fails.
  }
})();
