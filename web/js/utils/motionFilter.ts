// Match zone_filter.c's case-sensitive, comma-separated label matching.
// The built-in motion detector emits only the literal label "motion".
export function blocksMotion(model: string, mode: string, list: string): boolean {
  if (model !== 'motion' || !list) return false;
  const listed = list.split(',').some(label => /^ *motion *$/.test(label));
  return (mode === 'include' && !listed) || (mode === 'exclude' && listed);
}
