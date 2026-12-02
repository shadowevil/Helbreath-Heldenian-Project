// Edit this file for the server that will publish the site.
// Keep unpublished URLs and server details blank. This file is public.
const server_config = {
  name: 'Heldenian Project',
  description: 'The Heldenian Project brings Helbreath 3.82 to modern Windows and Linux.',
  connection: '',
  community_url: '',
  rules_url: '',
  downloads: [
    { platform: 'Windows', url: '' },
    { platform: 'Linux', url: '' },
  ],
  // These values are published manually. They can be removed with an empty array.
  server_details: [
    { label: 'Game', value: 'Helbreath 3.82' },
    { label: 'Client platforms', value: 'Windows / Linux' },
    { label: 'Level cap', value: '180 (project default)' },
  ],
  // Key by event ID. Include the time zone in any published schedule.
  event_schedule: {
    crusade: '',
    heldenian: '',
    apocalypse: '',
  },
  notices: [
    {
      category: 'Getting started',
      title: 'Your first steps in Helbreath',
      summary: 'Get the client, create a character, and learn where to find the tools you need.',
      body: 'Follow the installation instructions supplied with your server’s download. Once you are in game, open Help for controls and interface pointers. Check your server’s rules before entering contested areas.',
    },
    {
      category: 'World guide',
      title: 'Aresden, Elvine and the road between them',
      summary: 'Get to know the rival cities and the contested lands beyond their walls.',
      body: 'Use the world map explorer to compare the two capitals with Middleland, Battlefield and Rampart. The maps are drawn from the game client and show the terrain you will see in play.',
    },
  ],
};
