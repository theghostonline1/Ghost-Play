import * as F from '../../ghost-play/src/data/feeds.js';
const feed = await F.addFeed('https://archive.org/services/collection-rss.php?collection=prelinger');
const items = await F.items(feed);
console.log(feed.name, items.length, items.slice(0, 2).map(i => `${i.type} ${i.name} ${i.url.slice(0, 60)}`));
