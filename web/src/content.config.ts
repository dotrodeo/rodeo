// Astro 5 puts this at src/content.config.ts — NOT src/content/config.ts — and
// collections need an explicit loader. Both are easy to get wrong from older docs.
import { defineCollection } from 'astro:content';
import { docsLoader } from '@astrojs/starlight/loaders';
import { docsSchema } from '@astrojs/starlight/schema';

// The build log was removed on 2026-12-01; its collection, pages and posts are
// in git history if it comes back.

// Starlight owns /sdk/ and brings its own collection. It sits alongside the
// site's own pages rather than replacing their routing.
const docs = defineCollection({ loader: docsLoader(), schema: docsSchema() });

export const collections = { docs };
