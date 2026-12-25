import { BusinessError } from '@kit.BasicServicesKit'
import { http } from '@kit.NetworkKit'
import { util } from '@kit.ArkTS'
import { cryptoFramework } from '@kit.CryptoArchitectureKit'
import { asset } from '@kit.AssetStoreKit'
import { authorize, check, indexes, page, Remote } from './Book'

export interface Config {
  bucket: string
  region: string
  access: string
  secret: string
  enabled: boolean
}

export function bytes(value: string): Uint8Array {
  return new util.TextEncoder().encodeInto(value)
}

function alias(): asset.AssetMap {
  const map: asset.AssetMap = new Map()
  map.set(asset.Tag.ALIAS, bytes('mouselogi.cos'))
  return map
}

export async function saveAccount(config: Config): Promise<void> {
  const map = alias()
  map.set(asset.Tag.SECRET, bytes(JSON.stringify(config)))
  map.set(asset.Tag.CONFLICT_RESOLUTION, asset.ConflictResolution.OVERWRITE)
  await asset.add(map)
}

export async function account(): Promise<Config | undefined> {
  const query = alias()
  query.set(asset.Tag.RETURN_TYPE, asset.ReturnType.ALL)
  try {
    const rows = await asset.query(query)
    if (!rows.length) return undefined
    const raw = rows[0].get(asset.Tag.SECRET) as Uint8Array
    return JSON.parse(util.TextDecoder.create('utf-8').decodeToString(raw)) as Config
  } catch (err) {
    if ((err as BusinessError).code === 24000002) return undefined
    throw new Error("Asset query failed")
  }
}

async function digest(text: string, key: string): Promise<string> {
  let result: cryptoFramework.DataBlob
  if (key.length) {
    const sym = await cryptoFramework.createSymKeyGenerator('HMAC').convertKey({ data: bytes(key) })
    const mac = cryptoFramework.createMac('SHA1')
    await mac.init(sym)
    await mac.update({ data: bytes(text) })
    result = await mac.doFinal()
  } else {
    const md = cryptoFramework.createMd('SHA1')
    await md.update({ data: bytes(text) })
    result = await md.digest()
  }
  let hex = ''
  for (let i = 0; i < result.data.length; i++) {
    hex += result.data[i].toString(16).padStart(2, '0')
  }
  return hex
}

export class Cos implements Remote {
  private config: Config
  private host: string

  constructor(config: Config) {
    check(/^[a-z0-9-]+-[0-9]+$/.test(config.bucket) && /^[a-z0-9-]+$/.test(config.region))
    check(/^[A-Za-z0-9]+$/.test(config.access) && config.secret.length > 0)
    this.config = config
    this.host = config.bucket + '.cos.' + config.region + '.myqcloud.com'
  }

  private async request(path: string, query: string, body?: string): Promise<string> {
    const auth = await authorize(this.config.access, this.config.secret, this.host,
      body === undefined ? 'get' : 'put', path, query, Math.floor(Date.now() / 1000), digest)
    const options: http.HttpRequestOptions = {
      method: body === undefined ? http.RequestMethod.GET : http.RequestMethod.PUT,
      header: { 'Authorization': auth, 'Content-Type': 'application/octet-stream' },
      expectDataType: http.HttpDataType.STRING,
      usingCache: false,
      connectTimeout: 6000,
      readTimeout: 15000
    }
    if (body !== undefined) options.extraData = bytes(body).buffer as ArrayBuffer
    const client = http.createHttp()
    try {
      const r = await client.request('https://' + this.host + path + (query ? '?' + query : ''), options)
      check(r.responseCode === 200)
      return r.result as string
    } finally {
      client.destroy()
    }
  }

  async list(): Promise<Map<string, string>> {
    const tags = new Map<string, string>()
    let marker = ''
    do {
      const query = (marker ? 'marker=' + encodeURIComponent(marker) + '&' : '') +
        'prefix=' + encodeURIComponent(indexes)
      const next = page(await this.request('/', query), tags)
      check(!next || next > marker)
      marker = next
    } while (marker)
    return tags
  }

  get(key: string): Promise<string> {
    return this.request('/' + key, '')
  }

  async put(key: string, value: string): Promise<void> {
    await this.request('/' + key, '', value)
  }
}
