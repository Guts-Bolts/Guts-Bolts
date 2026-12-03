// Fyxa's eyes in the cloud (worker/fyxa-cloud.js): the newest screenshot goes to the model as a
// picture, it costs 2 steps, and if the model won't take it the step still gets answered.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeServer } from './helpers.mjs';
import { toWorkersAi, newestPicture, pictureType, kPictureSteps, kMaxPicture } from '../fyxa-cloud.js';

const jpeg = '/9j/4AAQSkZJRgABAQ' + 'A'.repeat(40);
const png = 'iVBORw0KGgo' + 'A'.repeat(40);
const built = [
  { role: 'user', content: 'Build a red tower' },
  { role: 'assistant', content: '', tool_calls: [{ function: { name: 'build', arguments: { parts: [] } } }, { function: { name: 'screenshot', arguments: {} } }] },
  { role: 'tool', name: 'build', content: 'Made 5 parts.' },
  { role: 'tool', name: 'screenshot', content: 'Here is the view.', images: [jpeg] },
];

function withAi(s, answer = { response: 'The tower looks right.', usage: { prompt_tokens: 3000, completion_tokens: 50 } }) {
  s.asked = [];
  s.env.AI = { run: async (model, input) => {
    s.asked.push(input);
    if (typeof answer === 'function') return answer(input);
    return answer;
  } };
  return s;
}
const hasImage = (messages) => messages.some((m) => Array.isArray(m.content) && m.content.some((c) => c.type === 'image_url'));

test('picture types are read from the first letters, and junk is refused', () => {
  assert.equal(pictureType(jpeg), 'image/jpeg');
  assert.equal(pictureType(png), 'image/png');
  assert.equal(pictureType('R0lGODlh'), '');                  // GIF: not sent
  assert.equal(pictureType('/9j/<script>'), '');              // not base64
  assert.equal(pictureType('/9j/' + 'A'.repeat(kMaxPicture)), '');   // too big
  assert.equal(newestPicture([{ role: 'user', content: 'hi' }]), null);
});

test("a tool's screenshot follows the tool answers as a picture the model can see", () => {
  const out = toWorkersAi(built);
  assert.deepEqual(out.map((m) => m.role), ['user', 'assistant', 'tool', 'tool', 'user']);
  assert.equal(out[3].content, 'Here is the view.');
  assert.equal(out[4].content[1].image_url.url, 'data:image/jpeg;base64,' + jpeg);
  assert.match(out[4].content[0].text, /screenshot/);
  // Without pictures (or a model that won't take them), nothing extra is sent.
  assert.equal(hasImage(toWorkersAi(built, false)), false);
  assert.equal(toWorkersAi(built, false).length, 4);
});

test('only the newest picture is sent, and a picture on a user message stays on it', () => {
  const two = [...built, { role: 'assistant', content: 'Looks short.' },
    { role: 'user', content: 'Like this one', images: [png] }];
  const out = toWorkersAi(two);
  assert.equal(out.filter((m) => Array.isArray(m.content)).length, 1);
  const last = out[out.length - 1];
  assert.equal(last.role, 'user');
  assert.equal(last.content[0].text, 'Like this one');
  assert.equal(last.content[1].image_url.url, 'data:image/png;base64,' + png);
});

test('a step with a picture costs 2 steps; the last step of the day goes without it', async () => {
  const s = withAi(makeServer());
  const ann = s.signUp('ann');
  const r = s.call(ann, 'fyxacloud.chat', { messages: built, tools: [] });
  assert.ok(r.ok, r.error);
  const a = await s.fyxaCloudAnswer(r);
  assert.ok(a.ok, a.error);
  assert.equal(a.usage.sawPicture, true);
  assert.ok(hasImage(s.asked[0].messages));
  assert.equal(s.call(ann, 'fyxacloud.usage').used, kPictureSteps);

  const limit = s.call(ann, 'fyxacloud.usage').limit;
  ann.fyxaCloud.steps = limit - 1;
  const last = s.call(ann, 'fyxacloud.chat', { messages: built, tools: [] });
  assert.ok(last.ok, last.error);
  assert.equal(hasImage(last.fyxaCloud.messages), false);
  assert.equal(s.call(ann, 'fyxacloud.usage').used, limit);
});

test("if the model won't take the picture, it answers without it and only 1 step counts", async () => {
  const s = withAi(makeServer(), (input) => {
    if (hasImage(input.messages)) throw new Error('image input not supported with tools');
    return { response: 'Built it (I could not see the picture).', usage: { prompt_tokens: 900, completion_tokens: 20 } };
  });
  const ann = s.signUp('ann');
  const a = await s.fyxaCloudAnswer(s.call(ann, 'fyxacloud.chat', { messages: built, tools: [] }));
  assert.ok(a.ok, a.error);
  assert.equal(a.usage.sawPicture, false);
  assert.equal(s.asked.length, 2);
  assert.equal(s.call(ann, 'fyxacloud.usage').used, 1);
});

test('if the cloud fails completely, the picture step is given back', async () => {
  const s = withAi(makeServer(), () => { throw new Error('busy'); });
  const ann = s.signUp('ann');
  const a = await s.fyxaCloudAnswer(s.call(ann, 'fyxacloud.chat', { messages: built, tools: [] }));
  assert.equal(a.ok, false);
  assert.match(a.error, /busy/);
  assert.equal(s.call(ann, 'fyxacloud.usage').used, 0);
});

test("Workers AI's own neuron count is used when it gives one", async () => {
  const s = withAi(makeServer(), { response: 'ok', usage: { prompt_tokens: 356, completion_tokens: 55, neurons: 4.7 } });
  const ann = s.signUp('ann');
  const a = await s.fyxaCloudAnswer(s.call(ann, 'fyxacloud.chat', { messages: [{ role: 'user', content: 'hi' }], tools: [] }));
  assert.equal(a.usage.neurons, 5);
});
