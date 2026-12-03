// The API members visible in this context: "ns.member kind" for functions,
// events (objects with addListener), enum objects and other properties, two
// levels below chrome (privacy.network.x, devtools.panels.x).
function summitWalk(root) {
  const out = {};
  const seen = new Set();
  const names = (object) => {
    const all = new Set();
    for (let o = object; o && o !== Object.prototype && o !== Function.prototype; o = Object.getPrototypeOf(o))
      for (const name of Object.getOwnPropertyNames(o)) if (name !== 'constructor') all.add(name);
    return [...all];
  };
  const walk = (object, prefix, depth) => {
    if (!object || seen.has(object)) return;
    seen.add(object);
    for (const name of names(object)) {
      let value;
      try { value = object[name]; } catch (error) { out[prefix + name] = 'throws'; continue; }
      const full = prefix + name;
      if (typeof value === 'function') out[full] = 'function';
      else if (value && typeof value === 'object' && typeof value.addListener === 'function') out[full] = 'event';
      else if (value && typeof value === 'object' && depth < 2
               && Object.values(value).length && Object.values(value).every((v) => typeof v === 'string'))
        out[full] = 'enum';
      else if (value && typeof value === 'object' && depth < 2) { out[full] = 'namespace'; walk(value, full + '.', depth + 1); }
      else out[full] = typeof value;
    }
  };
  walk(root, '', 0);
  return out;
}
