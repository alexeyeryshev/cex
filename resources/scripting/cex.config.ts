import { defineCexConfig } from "@cex/commands"

// Cex runs this file in-process and reloads it when you save.
// fetch and node:child_process require explicit SHA-256 approval.
export default defineCexConfig({
  transformations: {
    "trim-whitespace": {
      name: "Trim whitespace",
      description: "Remove leading and trailing whitespace",
      transform: (text: string) => text.trim(),
    },
  },
})
