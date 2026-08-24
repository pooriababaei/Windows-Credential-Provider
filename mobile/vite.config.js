import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

export default defineConfig({
  plugins: [react()],

  server: {
    // During development the app runs on Vite's dev server while the agent runs on
    // 8080. Proxying /api keeps the client code identical to production, where the
    // agent serves both the app and the API from one origin.
    proxy: {
      '/api': 'http://localhost:8080',
    },
  },

  build: {
    // The agent serves this directory statically.
    outDir: 'dist',
    emptyOutDir: true,
  },
});
