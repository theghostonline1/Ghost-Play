const SHIM = new URL('./core-shim.mjs', import.meta.url).href;
export async function resolve(specifier, context, next) {
  if (specifier === '@ps5-react/core' || specifier === 'react') return {url: SHIM, shortCircuit: true};
  return next(specifier, context);
}
