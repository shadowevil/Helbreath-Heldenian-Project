'use strict';

const site_theme = document.body.classList;
const labels = [
  ['gameplay', 'Gameplay'],
  ['world', 'World'],
  ['events', 'Wars & events'],
  ['news', site_theme.contains('the-tavern') ? 'Noticeboard' : 'News'],
];

const locations = [
  ['middleland', 'Middleland', 'Contested frontier', 'Between the rival kingdoms lies a meeting ground for hunters, patrols and enemy players. Learn the terrain before you make the crossing.'],
  ['aresden', 'Aresden', 'Capital city', 'Explore the streets and services of Aresden, one of the two rival capitals. Learn the route back to town before heading into the surrounding lands.'],
  ['elvine', 'Elvine', 'Capital city', 'Explore the other capital and its routes out of town. Compare its layout with Aresden before choosing where to make your home.'],
  ['battlefield', 'Battlefield', 'Heldenian', 'A Heldenian war map. Study its river crossings and open ground before going into battle.'],
  ['rampart', 'Rampart', 'Heldenian', 'A second Heldenian war map, with winding paths and fortified terrain.'],
];

const wars = [
  ['crusade', 'Crusade', 'Faction war', 'Aresden and Elvine call up commanders, constructors and soldiers. Rally with your city and look for orders at the command hall.'],
  ['heldenian', 'Heldenian', 'Battleground', 'The rival cities meet for a dedicated war on Battlefield or Rampart. Learn the map and check your server’s instructions before entering.'],
  ['apocalypse', 'Apocalypse', 'PvE event', 'Venture into the Apocalypse maps and fight your way toward Abaddon. Bring supplies and look for a group before heading in.'],
];

const game_scenes = [
  ['aresden', 'Aresden', 'Stone streets, walled approaches, and a capital worth fighting for.'],
  ['elvine', 'Elvine', 'A green stronghold on the other side of the rivalry.'],
  ['middleland', 'Middleland', 'Woodland, river crossings, and contested hunting grounds.'],
  ['abaddon', 'Abaddon’s lair', 'The dark terrain awaiting adventurers in Apocalypse.'],
];

const creatures = [
  ['dragon', 'Dragon', 'A towering creature straight from the Helbreath sprite atlas.'],
  ['ice-golem', 'Ice Golem', 'A hulking creature hewn from ice.'],
  ['dark-elf', 'Dark Elf', 'One of the adversaries you can meet on your travels.'],
  ['abaddon', 'Abaddon', 'The boss at the heart of Apocalypse.'],
];

const handbook = [
  ['How do I start?', 'Get the package for your operating system and follow the server’s installation instructions. Open the client, create or sign in to your account as directed, then make a character.'],
  ['How do I learn the controls?', 'Open the in-game Help window for interface and control guidance. Practice movement, attacking and using items near town before heading farther out.'],
  ['Where should I go first?', 'Learn your way to town services and pick a nearby hunting route. Use the maps on this site to recognize landmarks and check the server’s guidance before entering disputed territory.'],
  ['Where can I find server rules and help?', 'Use the rules and community links in Join the server when they are available. Follow the server team’s instructions for accounts, conduct and reporting a problem.'],
];

function escape_html(value) {
  return String(value).replace(/[&<>"']/g, character => ({
    '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;',
  })[character]);
}

function public_url(value) {
  if (typeof value !== 'string' || !value.trim()) return '';
  try {
    const url = new URL(value.trim(), document.baseURI);
    const is_local_file = url.protocol === 'file:' && document.location.protocol === 'file:'
      && !/^(?:[a-z][a-z\d+.-]*:|[\\/])/i.test(value.trim());
    return url.protocol === 'https:' || url.protocol === 'http:' || is_local_file
      ? escape_html(value.trim())
      : '';
  } catch {
    return '';
  }
}

function external_link(label, value, style = 'secondary') {
  const url = public_url(value);
  return url ? '<a class="button ' + style + '" href="' + url + '">' + escape_html(label) + '</a>' : '';
}

function title(kicker, heading, description = '') {
  return '<header class="section-title">' + (kicker ? '<p class="eyebrow">' + kicker + '</p>' : '') + '<h2>' + heading
    + '</h2>' + (description ? '<p>' + description + '</p>' : '') + '</header>';
}

function server_facts() {
  return server_config.server_details.map(({ label, value }) =>
    '<div><dt>' + escape_html(label) + '</dt><dd>' + escape_html(value) + '</dd></div>'
  ).join('');
}

function map_detail([id, name, type, description], eager = false) {
  const map_image = id === 'battlefield' ? 'battlefield.webp' : id + '-terrain.webp';
  const dimensions = id === 'battlefield' ? 'width="170" height="170"' : 'width="1200" height="800"';
  return '<div class="map-visual"><img src="assets/' + map_image + '" alt="Game terrain from '
    + name + '" ' + dimensions + (eager ? '' : ' loading="lazy"') + '></div>'
    + '<div class="map-copy"><p class="eyebrow">' + type + '</p><h3>' + name
    + '</h3><p>' + description + '</p></div>';
}

function world_section() {
  return title('World', 'Scout the realm', 'Choose a location to see its game terrain.')
    + '<div class="map-explorer"><div class="map-controls" role="group" aria-label="Choose a map">'
    + locations.map(([id, name], index) => '<button type="button" data-map="' + id
      + '" aria-controls="map-detail" aria-pressed="' + (index === 0) + '">' + name + '</button>').join('')
    + '</div><div class="map-detail" id="map-detail" aria-live="polite">'
    + map_detail(locations[0]) + '</div></div>';
}

function events_section() {
  return title('Wars & events', 'Take the field')
    + '<div class="event-grid">' + wars.map(([id, name, type, description]) => {
      const schedule = server_config.event_schedule[id];
      return '<article class="event-card"><p class="eyebrow">' + type + '</p><h3>'
        + name + '</h3><p>' + description + '</p><p class="schedule">'
        + (schedule ? escape_html(schedule) : 'Schedule to be announced') + '</p></article>';
    }).join('') + '</div>';
}

function news_section() {
  return title('Dispatches', site_theme.contains('the-tavern') ? 'The noticeboard' : 'Server notices')
    + '<div class="bulletins">' + (server_config.notices.length ? server_config.notices.map(notice =>
      '<details class="notice"><summary><span class="eyebrow">' + escape_html(notice.category)
      + '</span><strong>' + escape_html(notice.title) + '</strong><span>'
      + escape_html(notice.summary) + '</span></summary><p>' + escape_html(notice.body) + '</p></details>'
    ).join('') : '<p>No notices have been posted.</p>') + '</div>';
}

function guide_section() {
  return title('New players', 'Field handbook')
    + '<div class="handbook">' + handbook.map(([question, answer]) =>
      '<details><summary>' + question + '</summary><p>' + answer + '</p></details>'
    ).join('') + '</div>';
}

function play_section() {
  const download_links = server_config.downloads
    .map(({ platform, url }) => external_link('Download for ' + platform, url, 'primary')).join('');
  const community_links = external_link('Community', server_config.community_url)
    + external_link('Server rules', server_config.rules_url);
  const connection = server_config.connection.trim();
  return title('Play', 'Join the server', escape_html(server_config.description))
    + '<div class="play-panel"><div><h3>Game client</h3>'
    + (download_links ? '<div class="actions">' + download_links + '</div>'
      : '<p>Download links will appear here when the server publishes a client.</p>')
    + (connection ? '<div class="connection"><strong>Server address</strong><code data-address>'
      + escape_html(connection) + '</code><button type="button" class="button secondary" data-copy>Copy address</button>'
      + '<p class="copy-status" aria-live="polite"></p></div>' : '')
    + (community_links ? '<div class="actions community-links">' + community_links + '</div>' : '')
    + '</div>' + (server_config.server_details.length ? '<dl class="server-facts">' + server_facts() + '</dl>' : '') + '</div>';
}

const sections = {
  world: world_section, events: events_section, news: news_section,
  guide: guide_section, play: play_section,
};

const header = document.querySelector('[data-header]');
const footer = document.querySelector('[data-footer]');
const links = labels.map(([id, label]) => '<a href="#' + id + '">' + label + '</a>').join('');
header.innerHTML = '<div class="shell header-shell"><a href="#main" class="brand">'
  + '<img src="assets/mark.webp" width="290" height="435" alt=""><span><strong>Helbreath</strong>'
  + '<small data-server-name></small></span></a>'
  + '<nav aria-label="Main navigation">' + links + '</nav>'
  + '<a class="button primary header-play" href="#play">Download</a></div>';

footer.innerHTML = '<div class="shell footer-shell"><div><strong data-server-name></strong>'
  + '<p>Helbreath © 2004 Siementech Co., Ltd.</p></div><nav aria-label="Footer">'
  + '<a href="#guide">Player guide</a><a href="#main">Back to top</a>'
  + '<a href="index.html" data-gallery>Design gallery</a></nav></div>';

const page_name = window.location.pathname.split('/').pop();
document.querySelector('[data-gallery]').hidden = !page_name || page_name.toLowerCase() === 'index.html';

document.querySelectorAll('[data-server-name]').forEach(element => {
  element.textContent = server_config.name;
});
document.querySelectorAll('[data-section]').forEach(section => {
  section.innerHTML = sections[section.dataset.section]();
  section.querySelector('h2').id = section.id + '-heading';
  section.setAttribute('aria-labelledby', section.id + '-heading');
});
const gallery = document.querySelector('[data-gallery-images]');
if (gallery) {
  gallery.innerHTML = game_scenes.map(([id, name, description]) => (
    '<button type="button" class="scene-card" data-scene="' + id + '" aria-haspopup="dialog">'
    + '<img src="assets/' + id + '-terrain.webp" width="1200" height="800" alt="" loading="lazy">'
    + '<span class="scene-copy"><strong>' + name + '</strong><span>' + description
    + '</span><span class="scene-link">View terrain</span></span></button>'
  )).join('') + '<dialog class="art-dialog" aria-labelledby="art-heading">'
    + '<div class="art-dialog-bar"><h3 id="art-heading"></h3><form method="dialog">'
    + '<button class="button secondary">Close</button></form></div><img alt=""></dialog>';
  const dialog = gallery.querySelector('dialog');
  gallery.addEventListener('click', event => {
    const button = event.target.closest('button[data-scene]');
    if (!button) return;
    const [id, name] = game_scenes.find(scene => scene[0] === button.dataset.scene);
    dialog.querySelector('h3').textContent = name;
    const artwork = dialog.querySelector('img');
    artwork.src = 'assets/' + id + '-terrain.webp';
    artwork.alt = 'Rendered game terrain from ' + name;
    dialog.showModal();
  });
}

const mode_images = ['siege.webp', 'rampart-terrain.webp', 'apocalypse-art.webp'];
const modes = document.querySelector('[data-modes]');
const bestiary = document.querySelector('[data-bestiary]');

function feature_picker(element, heading, entries, render_detail) {
  const group = document.createElement('div');
  group.className = 'feature-choices';
  group.setAttribute('role', 'group');
  group.setAttribute('aria-label', heading);
  const detail = document.createElement('div');
  detail.className = 'feature-detail';
  detail.setAttribute('aria-live', 'polite');
  function select_entry(selected_index) {
    Array.from(group.children).forEach((button, index) => {
      button.setAttribute('aria-pressed', String(index === selected_index));
    });
    detail.innerHTML = render_detail(entries[selected_index], selected_index);
  }
  entries.forEach(([, name], index) => {
    const button = document.createElement('button');
    button.type = 'button';
    button.textContent = name;
    button.addEventListener('click', () => select_entry(index));
    group.append(button);
  });
  element.innerHTML = title('', heading);
  element.append(group, detail);
  select_entry(0);
}

if (modes) {
  feature_picker(modes, 'Choose your battlefield', wars, ([id, name, type, description], index) => (
    '<article class="mode-highlight"><img src="assets/' + mode_images[index] + '" alt="" width="1200" height="800">'
    + '<div><p class="eyebrow">' + type + '</p><h3>' + name + '</h3><p>' + description + '</p>'
    + '<p class="schedule">' + escape_html(server_config.event_schedule[id] || 'Schedule to be announced')
    + '</p><a class="button secondary" href="#events">All event details</a></div></article>'
  ));
}

if (bestiary) {
  feature_picker(bestiary, 'Meet the monsters', creatures, ([id, name, description]) => (
    '<article class="creature-highlight"><div class="creature-art"><img src="assets/creature-'
    + id + '.webp" alt="Original ' + name + ' game sprite"></div><div>'
    + '<p class="eyebrow">From the game</p><h3>' + name + '</h3><p>' + description + '</p></div></article>'
  ));
}

const map_controls = document.querySelector('.map-controls');
map_controls.addEventListener('click', event => {
  const button = event.target.closest('button[data-map]');
  if (!button || button.getAttribute('aria-pressed') === 'true') return;
  map_controls.querySelector('[aria-pressed="true"]').setAttribute('aria-pressed', 'false');
  button.setAttribute('aria-pressed', 'true');
  const location = locations.find(([id]) => id === button.dataset.map);
  document.querySelector('#map-detail').innerHTML = map_detail(location, true);
});

const copy_button = document.querySelector('[data-copy]');
copy_button?.addEventListener('click', async () => {
  const status = document.querySelector('.copy-status');
  try {
    await navigator.clipboard.writeText(server_config.connection.trim());
    status.textContent = 'Server address copied.';
  } catch {
    status.textContent = 'Select the server address above to copy it.';
  }
});
