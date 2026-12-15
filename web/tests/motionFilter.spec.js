import { blocksMotion } from '../js/utils/motionFilter.ts';

test.each([
  ['motion', 'include', 'person,car', true],
  ['motion', 'include', 'Motion', true],
  ['motion', 'include', 'person, motion ,car', false],
  ['motion', 'exclude', 'motion', true],
  ['motion', 'exclude', 'person', false],
  ['motion', 'none', 'motion', false],
  ['motion', 'include', '', false],
  ['api-detection', 'include', 'person', false],
  ['', 'include', 'person', false],
])('model %s, filter %s, list %j blocks motion: %s', (model, mode, list, expected) => {
  expect(blocksMotion(model, mode, list)).toBe(expected);
});
