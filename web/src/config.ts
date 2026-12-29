// Everything a maintainer might want to change in one place.

// Which GitHub repository the page's links go to: the source, the builds, the licence. That's
// Loopsie's own repo, which is not the one this site is built in, so GITHUB_REPOSITORY is no
// use here. RELEASE_REPO overrides it.
export const releaseRepo: string = process.env.RELEASE_REPO || "thoughtgrain/loopsie";

export const repoUrl = `https://github.com/${releaseRepo}`;
export const releasesUrl = `${repoUrl}/releases`;
export const docsUrl = (path: string) => `${repoUrl}/blob/main/${path}`;

// Polyend's own pages. Each device's downloads page carries its user manual and stock firmware.
export const polyend = {
  home: "https://polyend.com/",
  downloads: {
    original: "https://polyend.com/downloads/tracker-downloads/",
    plus: "https://polyend.com/downloads/tracker-plus-downloads/",
    mini: "https://polyend.com/downloads/tracker-mini-downloads/",
  },
  backstage: "https://backstage.polyend.com/",
  support: "https://backstage.polyend.com/t/how-to-contact-the-polyend-customer-support/15510",
};

export const recoveryVideo = "https://youtu.be/1F6wx2ftFVA";
