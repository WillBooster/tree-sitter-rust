import { playwright } from '@vitest/browser-playwright';
import { defineConfig } from 'vitest/config';
import { BaseSequencer, type TestSpecification } from 'vitest/node';

class NativeFirst extends BaseSequencer {
  override async sort(files: TestSpecification[]): Promise<TestSpecification[]> {
    // oxlint-disable-next-line unicorn/no-array-sort -- Vitest's BaseSequencer returns a new array.
    const ordered = await super.sort(files);
    // Vitest uses file size without cached timings, delaying the native build and example downloads.
    const index = ordered.findIndex(
      (file) => file.moduleId.endsWith('/test/unit/native.test.ts') && !this.ctx.cache.getTestSpecificationResult(file)
    );
    if (index > 0) ordered.unshift(...ordered.splice(index, 1));
    return ordered;
  }
}

export default defineConfig({
  test: {
    globals: true,
    projects: [
      {
        plugins: [
          {
            name: 'native-first',
            configureVitest({ project, vitest }) {
              const { sequence } = vitest.config;
              if (project.config.maxWorkers > 1 && sequence.sequencer === BaseSequencer) {
                sequence.sequencer = NativeFirst;
              }
            },
          },
        ],
        test: {
          name: 'node',
          testTimeout: 30_000,
          globalSetup: 'test/helpers/installCli.ts',
          include: ['test/unit/*.test.ts'],
        },
      },
      {
        test: {
          name: 'browser',
          include: ['test/unit/browser/*.test.ts'],
          browser: {
            enabled: true,
            provider: playwright(),
            headless: true,
            instances: [{ browser: 'chromium' }],
            screenshotFailures: false,
          },
        },
      },
    ],
  },
});
