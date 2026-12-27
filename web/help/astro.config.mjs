// @ts-check
import { unified } from '@astrojs/markdown-remark';
import { defineConfig } from 'astro/config';
import starlight from '@astrojs/starlight';

const appOrigin = 'https://safeparts-web.mustafamohsen.workers.dev';

/** @param {import('hast').Nodes} node */
function externalLinks(node) {
	if (node.type === 'element' && node.tagName === 'a') {
		const { href } = node.properties;
		if (typeof href === 'string' && /^https?:\/\//i.test(href) && new URL(href).origin !== appOrigin) {
			node.properties.target = '_blank';
			node.properties.rel = ['noopener', 'noreferrer'];
		}
	}
	if ('children' in node) node.children.forEach(externalLinks);
}

// https://astro.build/config
export default defineConfig({
	devToolbar: { enabled: false },
	// Preserve Markdown plugins and HTML-aware whitespace handling across Astro upgrades.
	markdown: { processor: unified({ rehypePlugins: [() => externalLinks] }) },
	compressHTML: true,
	// This Starlight site is deployed under the main web UI at `/help/`.
	base: '/help',
	// Build into the Vite app's dist directory so Netlify can publish both.
	outDir: '../dist/help',
	integrations: [
		starlight({
			// Keep these paths correct even when deployed under `base`.
			// Starlight does not automatically prefix absolute URLs with `base`.
			// (e.g. `/favicon.svg` would resolve to the domain root, not `/help/favicon.svg`).
			//
			// If you change `base`, update the explicit `/help/...` paths below.
			title: { en: 'Safeparts Help', ar: 'مساعدة Safeparts' },
			description:
				'Recover a secret from saved shares, practice splitting a note, or plan a backup with Safeparts.',
			defaultLocale: 'root',
			locales: {
				root: { label: 'English', lang: 'en' },
				ar: { label: 'العربية', lang: 'ar', dir: 'rtl' },
			},
			logo: {
				src: '../src/assets/logo-header.svg',
				alt: 'Safeparts',
			},
			// Starlight prefixes the configured `base` to this path.
			// Use a root-relative path so the final URL becomes `/help/favicon.svg`.
			favicon: '/favicon.svg',
			social: [
				{
					icon: 'github',
					label: 'GitHub',
					href: 'https://github.com/connectedloops/safeparts',
				},
				{
					icon: 'discord',
					label: 'Discord',
					href: 'https://discord.gg/ZaSfpcy8At',
				},
			],
			customCss: ['./src/styles/theme.css'],
			components: {
				SocialIcons: './src/components/SocialIcons.astro',
				ThemeProvider: './src/components/NoThemeSwitch.astro',
				ThemeSelect: './src/components/NoThemeSwitch.astro',
				Footer: './src/components/Footer.astro',
			},
			head: [
				{ tag: 'meta', attrs: { name: 'color-scheme', content: 'dark' } },
				{ tag: 'meta', attrs: { name: 'theme-color', content: '#102C48' } },
				{
					tag: 'script',
					content: `
try {
  localStorage.setItem('starlight-theme', 'dark');
} catch {
  // The static HTML already uses dark mode when storage is unavailable.
}
`,
				},
				{
					tag: 'link',
					attrs: { rel: 'apple-touch-icon', href: '/help/apple-touch-icon.png' },
				},
				{ tag: 'link', attrs: { rel: 'manifest', href: '/help/site.webmanifest' } },
				{ tag: 'link', attrs: { rel: 'preconnect', href: 'https://fonts.googleapis.com' } },
				{
					tag: 'link',
					attrs: { rel: 'preconnect', href: 'https://fonts.gstatic.com', crossorigin: '' },
				},
				{
					tag: 'link',
					attrs: {
						rel: 'stylesheet',
						href:
							'https://fonts.googleapis.com/css2?family=IBM+Plex+Sans:wght@400;600&family=IBM+Plex+Sans+Arabic:wght@400;600&family=JetBrains+Mono:wght@400;600&display=swap',
					},
				},
			],
			sidebar: [
				{
					label: 'Start here',
					translations: { ar: 'ابدأ هنا' },
					items: [{ slug: 'recover' }, { slug: 'getting-started' }, { slug: 'troubleshooting' }],
				},
				{
					label: 'Plan a backup',
					translations: { ar: 'التخطيط للنسخ الاحتياطي' },
					items: [{ slug: 'use-cases' }, { slug: 'security' }, { slug: 'encodings' }],
				},
				{
					label: 'Apps and installation',
					translations: { ar: 'التطبيقات والتثبيت' },
					items: [
						{ slug: 'web-ui' },
						{ slug: 'desktop' },
						{ slug: 'cli' },
						{ slug: 'tui' },
						{ slug: 'build-and-run' },
					],
				},
				{
					label: 'Operations',
					translations: { ar: 'العمليات' },
					items: [
						{ slug: 'it-devops-guide' },
						{ slug: 'it-devops-guide/cli-runbooks' },
						{ slug: 'it-devops-guide/break-glass' },
						{ slug: 'it-devops-guide/automation' },
					],
				},
				{
					label: 'Reference',
					translations: { ar: 'مراجع' },
					items: [{ slug: 'project' }, { slug: 'technical-design' }, { slug: 'changelog' }],
				},
				{
					label: 'Developers',
					translations: { ar: 'المطورون' },
					items: [
						{ slug: 'developer-guide' },
						{ slug: 'developer-guide/library-api' },
						{ slug: 'developer-guide/encodings-and-packets' },
						{ slug: 'developer-guide/testing-and-errors' },
					],
				},
			],
		}),
	],
});
