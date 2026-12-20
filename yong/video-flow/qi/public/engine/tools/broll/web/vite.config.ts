import { defineConfig } from 'vite';
import { svelte } from '@sveltejs/vite-plugin-svelte';
// 开发时把 /api、/thumb、/preview 转给本机 broll-core；构建产物放 dist，由 broll-core 托管或打进 Tauri。
export default defineConfig({
  plugins: [svelte()],
  base: './',
  server: { proxy: { '/api': { target: 'http://127.0.0.1:43299', changeOrigin: true }, '/thumb': 'http://127.0.0.1:43299', '/preview': 'http://127.0.0.1:43299' } },
  build: { outDir: 'dist', emptyOutDir: true, chunkSizeWarningLimit: 400 },
});
