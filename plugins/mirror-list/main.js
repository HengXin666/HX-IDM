// 镜像列表加速: 对 spec.source 逐条应用 {from, to} 规则, 命中的结果追加到 spec.mirrors.

function rewrite(url, rule) {
  let re;
  try { re = new RegExp(rule.from); } catch (e) { hx.log('bad rule regex', rule.from, e.message); return null; }
  if (!re.test(url)) return null;
  return url.replace(re, rule.to);
}

function accelerate(spec) {
  const rules = Array.isArray(hx.settings.rules) ? hx.settings.rules : [];
  const mirrors = (spec.mirrors || []).slice();
  for (const rule of rules) {
    if (!rule || typeof rule.from !== 'string' || typeof rule.to !== 'string') continue;
    const m = rewrite(spec.source, rule);
    if (m && m !== spec.source && mirrors.indexOf(m) < 0) mirrors.push(m);
  }
  spec.mirrors = mirrors;
  if (hx.settings.replaceSource && mirrors.length > 0) {
    const first = mirrors.shift();
    mirrors.push(spec.source);
    spec.source = first;
  }
  return spec;
}
