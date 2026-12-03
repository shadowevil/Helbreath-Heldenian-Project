HELBREATH / THE HELDENIAN PROJECT

Preview
Open index.html in a browser to compare these designs.

  Ash & Iron       ash-and-iron.html
  Beyond the Gates royal-atlas.html
  War Room         war-ledger.html
  Pixel Forge      the-tavern.html

All four run from local files and ordinary static hosting. Enable JavaScript
for the interactive sections, server details, and download links.

Publish one design
1. Create a new folder and copy these files into it.
   - The chosen design's HTML file, renamed to index.html
   - styles.css, site.js, server-config.js, and the assets directory
2. Set the public server name and description in server-config.js. Add download
   URLs, a connection address if players need one, and community and rules links.
   Relative URLs can point to files shipped in the same static host directory.
3. Review the server details, update the notices, and enter any published event
   times with their time zone. Blank schedules display "Schedule to be announced".
   The level cap shown initially is the project default.
4. Upload the folder contents to a static host. Open the published page and
   check its download links with the actual client packages.

The site shows the configuration you publish. To change it, update
server-config.js and republish. Keep credentials out of this public file.

Artwork
The wordmark, icon, maps, and creature sprites come from staged/client/data.
The terrain views combine staged/shared/mapdata with the project's tile art
using tools/map_renderer. The siege, mage, golem, hammer and swords come from
working/classic_ui/artwork.

Two illustrations were created with built-in ImageGen.
  frontier-art.webp   Middleland at dusk, with a citadel, river bridge,
                      and adventurers in painterly old-school fantasy key art.
  apocalypse-art.webp A winged demon and spellcasters in a ruined underground
                      citadel, in a violet and amber dark-fantasy palette.

The illustrations are promotional art. The map and creature galleries use
game assets. All referenced images are shipped as local WebP files in assets/.
