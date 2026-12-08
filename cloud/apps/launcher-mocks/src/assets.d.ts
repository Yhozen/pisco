// SPDX-License-Identifier: GPL-2.0-or-later
// What Vite gives for an imported image: its URL.
declare module "*.png" {
  const url: string;
  export default url;
}
