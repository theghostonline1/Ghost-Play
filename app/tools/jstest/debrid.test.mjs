import * as D from '../../ghost-play/src/data/debrid.js';
for (const id of ['realdebrid', 'alldebrid']) {
  try {
    const s = await D.startSignIn(id);
    console.log(id, s.url, s.code, s.expiresIn, await s.poll());
  } catch (e) { console.log(id, 'ERR', e.message); }
}
try { await D.signInWithKey('torbox', 'not-a-key'); } catch (e) { console.log('torbox', e.message); }
try { await D.signInWithKey('premiumize', 'not-a-key'); } catch (e) { console.log('premiumize', e.message); }
try { await D.signInWithKey('debridlink', 'not-a-key'); } catch (e) { console.log('debridlink', e.message); }
console.log('signed in:', D.signedInList());
