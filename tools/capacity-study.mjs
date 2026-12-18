// Bounded demonstration for the checked-in progressive-05 fixture only.
import { mkdtempSync, readFileSync, writeFileSync, rmSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { spawnSync } from 'node:child_process'

const choices = [...new Set(process.argv.slice(2))]
if (!choices.length || choices.length > 8 || choices.some(x => !/^[1-9][0-9]?$/.test(x))) {
  throw new Error('请指定 1 至 8 个候选容量，整数范围 1–99')
}
const source = readFileSync(new URL('../examples/progressive-05.pfl', import.meta.url), 'utf8')
const device = /^E1 type=equipment name="汽车吊" capacity=1\r?$/gm
if (source.match(device)?.length !== 1) throw new Error('示例 E1 已变化，请先核对输入')
const dir = mkdtempSync(join(tmpdir(), 'planforge-'))
function run(...args) {
  const result = spawnSync('planforge-cli', [...args, '--json'], {encoding: 'utf8', timeout: 60000})
  if (result.error) throw result.error
  const data = JSON.parse(result.stdout)
  if (result.status !== 0) throw new Error([args[0], result.status, data.status, data.termination_reason,
    JSON.stringify(data.pending_task_ids ?? data.diagnostics)].join(' '))
  return data
}
try {
  const base = join(dir, 'base.pfl')
  writeFileSync(base, source)
  const evaluated = []
  for (const capacity of choices) {
    try {
      const file = join(dir, capacity + '.pfl')
      writeFileSync(file, source.replace(device, line => line.replace('capacity=1', 'capacity=' + capacity)))
      run('validate', file)
      const plan = run('solve', file)
      const diff = run('compare', base, file)
      if (diff.status !== 'compared' || diff.comparison_limits.length ||
          ![plan, diff.baseline, diff.alternative].every(side => side.complete && side.status === 'feasible') ||
          !Number.isFinite(diff.finish_delta_ms)) throw new Error(diff.comparison_limits.join(', ') || '无完整可比方案')
      evaluated.push({capacity, finish: plan.summary.forecast_finish, delta_ms: diff.finish_delta_ms})
    } catch (error) {
      console.error('容量', capacity, error.message)
    }
  }
  console.table(evaluated)
  const best = Math.min(...evaluated.map(x => x.delta_ms))
  if (evaluated.length) console.log('已评估且完整可比的候选中，最早完工的容量', evaluated.filter(x => x.delta_ms === best).map(x => x.capacity))
  else process.exitCode = 1
} finally {
  rmSync(dir, {recursive: true, force: true})
}
